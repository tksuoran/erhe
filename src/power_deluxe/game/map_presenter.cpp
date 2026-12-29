#include "game/map_presenter.hpp"

#include "game/ui_style.hpp"
#include "attack_odds.hpp"
#include "game_rules.hpp"
#include "game_state.hpp"
#include "map_view_source.hpp"
#include "map_window.hpp"
#include "movement.hpp"
#include "player_control.hpp"
#include "player_view.hpp"
#include "rule_helpers.hpp"
#include "tile_renderer.hpp"
#include "tile_shape.hpp"
#include "tiles.hpp"
#include "ui_scale.hpp"

#include <imgui/imgui.h>

#include <algorithm>
#include <array>
#include <optional>
#include <span>

namespace power_deluxe {

namespace {

constexpr int      no_unit_tile      = 7;           // special unit tile
constexpr uint32_t selection_color   = 0xff00ffffu; // 0xAABBGGRR
constexpr uint32_t move_color        = 0xff40ff40u;
constexpr uint32_t move_area_tint    = 0x55005500u; // premultiplied: the terrain keeps its green and loses a third of its red and blue
constexpr uint32_t damage_area_tint  = 0xaa0055aau; // orange: keeps its red, loses a third of its green and two thirds of its blue
constexpr uint32_t fuel_risk_tint    = 0xbb0000bbu; // red: keeps its red, loses about three quarters of its green and blue
constexpr uint32_t attack_color      = 0xff3030ffu;
constexpr uint32_t path_color        = 0xffffffffu;
constexpr uint32_t aim_color         = 0xffffffffu;
constexpr uint32_t range_color       = 0xffff10ffu; // of the border of the range and of the hexes with enemies in it
constexpr uint32_t fuel_reach_color  = 0xff0060ffu; // orange; fuel_reach_text_color and fuel_return_text_color are the same for texts
constexpr uint32_t fuel_return_color = 0xffffff48u; // light blue

}

Map_presenter::Map_presenter(
    Map_window&          map_window,
    Player_control&      control,
    Tile_renderer&       tile_renderer,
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
    m_is_fuel_range_old = false;
    m_animation.clear();
    m_animation.set_tiles(nullptr);
    m_sounds   .start((control != nullptr) ? Listener::player : Listener::observer);
    m_sounds   .set_tiles(nullptr);
    m_unit_marks.set_tiles(nullptr);
    m_products.clear();
    m_map_window.set_marks({});
    m_fuel_range.set_tiles(nullptr);
}

void Map_presenter::set_settings(const View_settings& settings)
{
    const bool is_new_fuel_range = settings.fuel_range != m_settings.fuel_range;
    m_settings = settings;
    m_animation .set_settings(settings);
    m_sounds    .set_settings(settings);
    m_unit_marks.set_settings(settings);
    const Unit_images unit_images = (settings.svg_icons == Mark_display::on) ? Unit_images::icons : Unit_images::tileset;
    m_map_window   .set_unit_images(unit_images);
    m_tile_renderer.set_unit_images(unit_images);
    if (m_source->get_view() == nullptr) {
        return;
    }
    update_unit_marks();
    if (is_new_fuel_range) {
        update_fuel_range();
        update_markers();
    }
}

void Map_presenter::start()
{
    const Map& terrain = m_source->get_view()->known_terrain.terrain;
    m_unit_tiles.reset(terrain.width(), terrain.height(), m_tile_renderer.get_special_unit_tile(Special_unit_tiles::fog_of_war));
    m_animation.set_tiles(m_source->get_tiles());
    m_sounds   .set_tiles(m_source->get_tiles());
    m_unit_marks.set_tiles(m_source->get_tiles());
    m_fuel_range.set_tiles(m_source->get_tiles());
    m_is_fuel_range_old = false;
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
        set_unit_tile(unit.location);
    }
    for (const Enemy_unit& unit : view.enemy_units) {
        set_unit_tile(unit.location);
    }
    update_unit_marks();
    if ((m_selected_unit != no_unit_id) && (m_selected_unit == m_fuel_range.get_unit())) {
        m_is_fuel_range_old = true; // of the same unit: update_sprites() makes it once for all views of a slide
    } else {
        update_fuel_range();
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
    update_unit_marks();
    if (m_selected_unit != old_unit) {
        update_fuel_range(); // everything else that it depends on comes with a view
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
        set_unit_tile(position);
    }
}

void Map_presenter::set_unit_tile(const Tile_coordinate position)
{
    const std::optional<Hex_units> units = find_units(position, Unit_choice::no_sprites);
    if (units.has_value()) {
        m_unit_tiles.set_unit_tile(position, units.value().unit_tile, units.value().opacity);
    } else {
        m_unit_tiles.set_unit_tile(position, m_tile_renderer.get_special_unit_tile(no_unit_tile));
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

auto Map_presenter::get_time_to_change() const -> std::optional<double>
{
    if (m_animation.is_running() || m_are_sprites_old) {
        return 0.0;
    }
    const Unit* const unit = m_source->get_selected_unit();
    return (unit != nullptr) ? std::optional<double>{m_animation.get_time_to_opacity_change()} : std::nullopt;
}

auto Map_presenter::get_animation() -> Map_animation&
{
    return m_animation;
}

auto Map_presenter::get_sounds() const -> const Map_sounds&
{
    return m_sounds;
}

auto Map_presenter::get_unit_marks() const -> const Unit_marks&
{
    return m_unit_marks;
}

auto Map_presenter::get_fuel_range() const -> const Fuel_range&
{
    return m_fuel_range;
}

void Map_presenter::update_unit_marks()
{
    m_unit_marks.update(*m_source->get_view(), m_control, m_animation, m_selected_unit);
    m_mark_sprites.clear();
    update_products();
    update_city_names();
    for (const City_product& product : m_products) {
        if (product.city != m_selected_unit) { // that one is a sprite, and so is its product
            add_product_image(product, 1.0f, m_mark_sprites);
        }
    }
    const std::span<const Map_sprite> hex_marks = m_unit_marks.get_hex_marks();
    m_mark_sprites.insert(m_mark_sprites.end(), hex_marks.begin(), hex_marks.end());
    m_map_window.set_marks(m_mark_sprites);
    m_are_sprites_old = true; // they have marks too
}

void Map_presenter::update_products()
{
    m_products.clear();
    if (m_settings.production == Mark_display::off) {
        return;
    }
    const Player_view& view     = *m_source->get_view();
    const Tiles&       tiles    = *m_source->get_tiles();
    const Unit* const  selected = m_source->get_selected_unit();
    for (const Unit& city : view.own_units) {
        const bool is_covered = (selected != nullptr) && (selected->id != city.id) && (selected->location == city.location);
        if (!is_city(tiles, city) || (city.production == Unit_none) || is_covered) {
            continue;
        }
        const int time    = get_production_time(tiles, view.known_terrain.terrain, city, city.production, view.parameters.production_factor);
        const int percent = std::clamp((100 * city.production_progress) / std::max(1, time), 0, 100);
        m_products.push_back(City_product{.city = city.id, .location = city.location, .player = city.player, .type = city.production, .percent = percent});
    }
}

void Map_presenter::update_city_names()
{
    constexpr glm::vec2 below_the_hex{0.5f * static_cast<float>(Tile_shape::full_width), static_cast<float>(Tile_shape::height)};

    m_labels.clear();
    if (m_settings.city_names == Mark_display::on) {
        const Player_view& view = *m_source->get_view();
        for (const Unit& city : view.own_units) {
            if (is_city(*m_source->get_tiles(), city)) {
                m_labels.push_back(Map_label{.position = city.location, .texel_top = below_the_hex, .text = city.name});
            }
        }
        const std::size_t own_count = m_labels.size();
        for (const City_name& place : view.known_terrain.city_names) { // those that are free or of others
            const auto is_here = [&place](const Map_label& label) -> bool { return label.position == place.location; };
            if (std::none_of(m_labels.begin(), m_labels.begin() + static_cast<std::ptrdiff_t>(own_count), is_here)) {
                m_labels.push_back(Map_label{.position = place.location, .texel_top = below_the_hex, .text = place.name});
            }
        }
    }
    m_map_window.set_labels(m_labels);
}

void Map_presenter::add_product_image(const City_product& product, const float opacity, std::vector<Map_sprite>& out_sprites) const
{
    const unit_tile_t    unit_tile     = m_tile_renderer.get_single_unit_tile(product.player, product.type);
    constexpr float      scale         = 0.5f;
    constexpr glm::ivec2 plate_position{2, 1}; // over the windows of the city, inside of the outline
    constexpr glm::ivec2 plate_size    {10, 8};
    constexpr uint32_t   plate_color   = 0xff000000u;
    constexpr glm::ivec2 bar_position  {3, 7};  // above the health bar, as wide
    constexpr int        bar_width     {8};
    constexpr uint32_t   bar_color     = 0xff0078ffu; // linear 0xAABBGGRR: amber, as in the Selection window
    const int            width         = (product.percent > 0) ? std::max(1, (bar_width * product.percent) / 100) : 0;
    out_sprites.push_back(
        Map_sprite{.position = product.location, .texel_offset = glm::vec2{plate_position}, .size = plate_size, .opacity = opacity, .fill = plate_color}
    );
    out_sprites.push_back(
        Map_sprite{
            .position     = product.location,
            .texel_offset = glm::vec2{0.5f * (1.0f - scale) * static_cast<float>(Tile_shape::full_width), 1.0f},
            .shape        = m_tile_renderer.get_unit_shape(unit_tile),
            .opacity      = opacity,
            .scale        = scale,
            .unit_tile    = unit_tile
        }
    );
    if (width > 0) {
        out_sprites.push_back(
            Map_sprite{.position = product.location, .texel_offset = glm::vec2{bar_position}, .size = glm::ivec2{width, 1}, .opacity = opacity, .fill = bar_color}
        );
    }
}

auto Map_presenter::get_products() const -> std::span<const City_product>
{
    return m_products;
}

void Map_presenter::update_fuel_range()
{
    const Unit* const unit = m_source->get_selected_unit();
    m_is_fuel_range_old = false;
    if ((unit != nullptr) && (m_control != nullptr) && (m_settings.fuel_range == Mark_display::on)) {
        m_fuel_range.update(m_control->get_known_state(), *unit);
    } else {
        m_fuel_range.clear();
    }
}

void Map_presenter::update_sprites()
{
    // A unit that has come to its hex is a tile again
    bool has_move_end = false;
    for (const Animation_moment& moment : m_animation.get_moments()) {
        if (moment.kind == Moment_kind::move_end) {
            update_unit_tile(moment.position);
            has_move_end = true;
        }
        m_are_sprites_old = true;
    }
    if (has_move_end) {
        update_unit_marks();
    }
    if (m_is_fuel_range_old && !m_animation.is_running()) {
        update_fuel_range();
        update_markers();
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
        for (const City_product& product : m_products) {
            if (product.city == unit->id) {
                add_product_image(product, opacity, m_sprites);
            }
        }
        m_unit_marks.add_unit_marks(*unit, Map_place{.position = unit->location}, opacity, m_sprites);
    }
    m_animation.get_sprites(m_unit_sprites, m_explosion_sprites);
    for (const Unit_sprite& sprite : m_unit_sprites) {
        add_unit_sprite(sprite.player, sprite.type, sprite.mode, sprite.position, sprite.texel_offset, 1.0f);
        const Unit* const own_unit = m_source->get_view()->find_own_unit(sprite.unit); // not one that is destroyed
        if (own_unit != nullptr) {
            m_unit_marks.add_unit_marks(*own_unit, Map_place{.position = sprite.position, .texel_offset = sprite.texel_offset}, 1.0f, m_sprites);
        }
        const Enemy_unit* const enemy_unit = m_source->get_view()->find_enemy_unit(sprite.unit);
        if (enemy_unit != nullptr) {
            m_unit_marks.add_enemy_marks(*enemy_unit, Map_place{.position = sprite.position, .texel_offset = sprite.texel_offset}, m_sprites);
        }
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
    point_to_selection();
}

void Map_presenter::point_to_selection()
{
    const Player_view& view = *m_source->get_view();
    const Unit* const  unit = m_source->get_selected_unit();
    if (unit == nullptr) {
        m_map_window.set_pointed_place(std::nullopt);
        return;
    }
    for (const Unit* i = unit; i != nullptr; i = view.find_own_unit(i->carrier)) {
        if (!m_animation.is_sliding(i->id)) {
            continue;
        }
        for (const Unit_sprite& sprite : m_unit_sprites) {
            if (sprite.unit == i->id) {
                m_map_window.set_pointed_place(Map_place{.position = sprite.position, .texel_offset = sprite.texel_offset});
            }
        }
        return; // under a city that it has not left yet it has no sprite: the triangles stay
    }
    m_map_window.set_pointed_place(Map_place{.position = unit->location});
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
    const unit_tile_t unit_tile = m_tile_renderer.get_single_unit_tile(*m_source->get_tiles(), player, type, mode);
    m_sprites.push_back(
        Map_sprite{
            .position     = position,
            .texel_offset = texel_offset,
            .shape        = m_tile_renderer.get_unit_shape(unit_tile),
            .opacity      = (mode == Unit_mode::low) ? (0.5f * opacity) : opacity, // hidden
            .unit_tile    = unit_tile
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

}

auto Map_presenter::get_distance(const Tile_coordinate position) const -> std::optional<int>
{
    const Unit* const unit = (m_source != nullptr) ? m_source->get_selected_unit() : nullptr;
    if ((unit == nullptr) || (unit->location == position)) {
        return std::nullopt;
    }
    return m_source->get_view()->known_terrain.terrain.distance(unit->location, position);
}

void Map_presenter::terrain_text(const Tile_coordinate position) const
{
    const Known_terrain&     known_terrain = m_source->get_view()->known_terrain;
    const std::optional<int> distance      = get_distance(position);
    if (!known_terrain.is_known(position)) {
        ImGui::Text("Not explored (%d, %d)", position.x, position.y);
        return;
    }
    const Tiles&        tiles   = *m_source->get_tiles();
    const Terrain_type& terrain = get_terrain_type_at(tiles, known_terrain.terrain, position);
    if (distance.has_value()) {
        ImGui::Text("%s (%d, %d)   Distance %d", terrain.name.c_str(), position.x, position.y, distance.value());
    } else {
        ImGui::Text("%s (%d, %d)", terrain.name.c_str(), position.x, position.y);
    }
    ImGui::Text("Terrain threat %d   Move cost %d   Combat defense x%.1f", terrain.threat, terrain.move_cost, terrain.defence_bonus / 10.0);

    const Unit* const unit = (m_control != nullptr) ? m_control->get_selected_unit() : nullptr;
    if ((unit == nullptr) || (unit->location == position)) {
        return;
    }
    const Unit_type& unit_type = tiles.get_unit_type(unit->type);
    if ((unit_type.city_size > 0) || ((terrain.move_type_allow_mask & unit_type.move_type_bits) == 0u)) {
        return;
    }
    const int damage = get_max_terrain_damage(tiles, m_control->get_known_state(), *unit, position);
    if (damage > 0) {
        const double chance = 100.0 * damage / (damage + 1.0);
        ImGui::TextColored(warning_color, "%s has a %.1f%% chance of losing 1-%d HP on entry", unit_type.name.c_str(), chance, damage);
    } else {
        ImGui::TextDisabled("%s takes no terrain damage on entry", unit_type.name.c_str());
    }
    const Move_area* const area = m_source->get_move_area();
    const Fuel_risk* const risk = (area != nullptr) ? area->find_fuel_risk(position) : nullptr;
    if (risk != nullptr) {
        fuel_risk_text(*unit, *risk);
    }
}

void Map_presenter::fuel_risk_text(const Unit& unit, const Fuel_risk& risk) const
{
    const Tiles&       tiles = *m_source->get_tiles();
    const Player_view& view  = *m_source->get_view();
    if (!risk.fuel_left.has_value()) {
        ImGui::TextColored(bad_color, "The fuel runs out on the way there");
    } else if (!risk.place.has_value()) {
        ImGui::TextColored(bad_color, "No way back to fuel: %d fuel left after entering, no own city or carrier in reach", risk.fuel_left.value());
    } else {
        const bool is_city_place = has_own_city(tiles, m_control->get_known_state(), unit.player, risk.place.value());
        ImGui::TextColored(
            bad_color, "No way back to fuel: %d fuel left after entering, %s is %d away",
            risk.fuel_left.value(), is_city_place ? view.get_city_name(risk.place.value()).c_str() : "the nearest carrier", risk.step_count
        );
    }
    const auto is_free_city = [&](const Tile_coordinate position) -> bool {
        return
            view.known_terrain.is_known(position) &&
            (get_terrain_type_at(tiles, view.known_terrain.terrain, position).city_size > 0) &&
            !has_city_unit(tiles, view, position);
    };
    if (is_free_city(unit.location) || is_free_city(risk.position)) {
        ImGui::TextColored(warning_color, "A free city gives no fuel until you capture it");
    }
}

void Map_presenter::units_text(const Tile_coordinate position) const
{
    constexpr int      max_shown_units = 3; // the fourth line tells the rest
    const Player_view& view            = *m_source->get_view();
    const Tiles&       tiles           = *m_source->get_tiles();
    int                shown_count     = 0;
    int                hidden_count    = 0;
    const auto unit_line = [&](const int player, const unit_t type, const Unit_mode mode, const std::optional<int> hit_points) -> void {
        if (shown_count == max_shown_units) {
            ++hidden_count;
            return;
        }
        ++shown_count;
        const bool is_player = (player >= 0) && (player < static_cast<int>(view.players.size()));
        if (is_player) {
            m_tile_renderer.unit_image(m_tile_renderer.get_single_unit_tile(tiles, player, type, mode), 1);
            ImGui::SameLine();
        }
        const char* const owner     = is_player ? view.players[static_cast<std::size_t>(player)].name.c_str() : "No owner";
        const char* const note      = (player == view.player) ? " (you)" : "";
        const Unit_type&  unit_type = tiles.get_unit_type(type);
        const std::string* const city_name = (unit_type.city_size > 0) ? &view.get_city_name(position) : nullptr; // no copy, it is drawn each frame
        if ((city_name != nullptr) && !city_name->empty()) {
            ImGui::Text("%s%s: the city %s", owner, note, city_name->c_str());
        } else if (hit_points.has_value() && (unit_type.city_size == 0)) {
            ImGui::Text("%s%s: %s, hp %d of %d", owner, note, unit_type.name.c_str(), hit_points.value(), unit_type.hit_points);
        } else {
            ImGui::Text("%s%s: %s", owner, note, unit_type.name.c_str());
        }
    };
    for (const Unit& unit : view.own_units) {
        if ((unit.location == position) && (unit.carrier == no_unit_id)) {
            unit_line(unit.player, unit.type, unit.mode, unit.hit_points);
        }
    }
    for (const Enemy_unit& enemy : view.enemy_units) {
        if (enemy.location == position) {
            unit_line(enemy.player, enemy.type, enemy.mode, enemy.hit_points);
        }
    }
    if (hidden_count > 0) {
        ImGui::TextDisabled("and %d more", hidden_count);
    }
}

void Map_presenter::odds_text() const
{
    const Attack_odds* const  odds         = (m_control != nullptr) ? m_control->get_pointed_odds() : nullptr;
    const Terrain_odds* const       terrain_odds = (m_control != nullptr) ? m_control->get_terrain_odds() : nullptr;
    const Demolition_preview* const demolition   = (m_control != nullptr) ? m_control->get_demolition_preview() : nullptr;
    if (demolition != nullptr) {
        ImGui::TextUnformatted(demolition->text.c_str());
    } else if (odds != nullptr) {
        ImGui::TextUnformatted(odds->chance_text.c_str());
        ImGui::TextUnformatted(odds->left_text.c_str());
        for (const std::string* const text : {&odds->loss_text, &odds->shots_text}) {
            if (!text->empty()) {
                ImGui::TextUnformatted(text->c_str());
            }
        }
    } else if (terrain_odds != nullptr) {
        ImGui::TextUnformatted(terrain_odds->chance_text.c_str());
        ImGui::TextUnformatted(terrain_odds->shots_text.c_str());
    }
}

void Map_presenter::odds_notes_text(const Hex_info_layout layout) const
{
    const Attack_odds* const  odds         = (m_control != nullptr) ? m_control->get_pointed_odds() : nullptr;
    const Terrain_odds* const       terrain_odds = (m_control != nullptr) ? m_control->get_terrain_odds() : nullptr;
    const Demolition_preview* const demolition   = (m_control != nullptr) ? m_control->get_demolition_preview() : nullptr;
    if (demolition != nullptr) {
        if ((layout == Hex_info_layout::card) && (demolition->now == Command_result::ok)) {
            return; // the note names the right click
        }
        ImGui::PushStyleColor(ImGuiCol_Text, (demolition->now != Command_result::ok) ? warning_color : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("%s", demolition->note.c_str());
        ImGui::PopStyleColor();
    } else if (odds != nullptr) {
        if (!odds->notes.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, warning_color);
            ImGui::TextWrapped("%s", odds->notes.front().c_str());
            ImGui::PopStyleColor();
        }
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("%s", odds->assumption_text.c_str());
        ImGui::PopStyleColor();
    } else if (terrain_odds != nullptr) {
        ImGui::PushStyleColor(ImGuiCol_Text, (terrain_odds->now != Command_result::ok) ? warning_color : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("%s", terrain_odds->note.c_str());
        ImGui::PopStyleColor();
    }
}

void Map_presenter::hover_imgui(const std::optional<Tile_coordinate> position, const Hex_info_layout layout) const
{
    if (!position.has_value() || (m_source == nullptr) || (m_source->get_view() == nullptr)) {
        ImGui::TextDisabled("Point at a hex of the map");
        return;
    }
    if (layout == Hex_info_layout::card) {
        terrain_text(position.value());
        ImGui::Separator();
        units_text(position.value());
        odds_text();
        odds_notes_text(layout);
        return;
    }
    if (!ImGui::BeginTable("##hex_info", 4, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerV)) {
        return;
    }
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    terrain_text(position.value());
    ImGui::TableNextColumn();
    units_text(position.value());
    ImGui::TableNextColumn();
    odds_text();
    ImGui::TableNextColumn();
    odds_notes_text(layout);
    ImGui::EndTable();
}

void Map_presenter::update_markers()
{
    m_markers.clear();
    add_fuel_markers();
    add_range_markers();
    add_demolition_markers();
    add_move_markers();
    for (const Neighbor_hex& neighbor : m_source->get_neighbors()) {
        if (neighbor.use == Neighbor_use::move) {
            continue; // in the move area
        }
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
    add_aim_markers();
    m_map_window.set_markers(m_markers);
}

void Map_presenter::add_move_markers()
{
    const Move_area* const area = m_source->get_move_area();
    m_tinted_hexes.clear();
    if (area == nullptr) {
        m_map_window.set_tinted_hexes(m_tinted_hexes);
        return;
    }
    for (const Tile_coordinate position : area->hexes) {
        const bool can_damage = (std::find(area->damage_hexes.begin(), area->damage_hexes.end(), position) != area->damage_hexes.end());
        const bool risks_fuel = area->find_fuel_risk(position) != nullptr;
        const uint32_t tint = risks_fuel ? fuel_risk_tint : (can_damage ? damage_area_tint : move_area_tint);
        m_tinted_hexes.push_back(Tinted_hex{.position = position, .tint = tint});
    }
    m_map_window.set_tinted_hexes(m_tinted_hexes);
    for (const Area_edge& edge : area->edges) {
        m_markers.push_back(Map_marker{.position = edge.position, .shape = Map_marker_shape::edge, .color = move_color, .side = edge.side});
    }
}

void Map_presenter::add_fuel_markers()
{
    for (const Area_edge& edge : m_fuel_range.get_reach_edges()) {
        m_markers.push_back(Map_marker{.position = edge.position, .shape = Map_marker_shape::edge, .color = fuel_reach_color, .side = edge.side});
    }
    for (const Area_edge& edge : m_fuel_range.get_return_edges()) {
        m_markers.push_back(Map_marker{.position = edge.position, .shape = Map_marker_shape::edge, .color = fuel_return_color, .side = edge.side});
    }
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

void Map_presenter::add_demolition_markers()
{
    if (m_control == nullptr) {
        return;
    }
    for (const Tile_coordinate position : m_control->get_demolition_hexes()) {
        m_markers.push_back(Map_marker{.position = position, .shape = Map_marker_shape::dot, .color = range_color});
    }
}

void Map_presenter::add_aim_markers()
{
    if ((m_control == nullptr) || !m_control->get_aim().target.has_value()) {
        return;
    }
    for (direction_t side = direction_first; side <= direction_last; ++side) {
        m_markers.push_back(Map_marker{.position = m_control->get_aim().target.value(), .shape = Map_marker_shape::edge, .color = aim_color, .side = side});
    }
}

// The city when there is one, the unit when it is alone, and otherwise what kinds of units are there
auto Map_presenter::find_units(const Tile_coordinate position) const -> std::optional<Hex_units>
{
    return find_units(position, Unit_choice::all);
}

auto Map_presenter::find_units(const Tile_coordinate position, const Unit_choice choice) const -> std::optional<Hex_units>
{
    bool                                    are_all_hidden{true};
    const Player_view&                      view  = *m_source->get_view();
    const Tiles&                            tiles = *m_source->get_tiles();
    int                                     unit_count  {0};
    int                                     first_player{0};
    unit_t                                  first_type  {Unit_none};
    Unit_mode                               first_mode  {Unit_mode::normal};
    std::optional<unit_tile_t>              city_tile;
    std::array<int, Battle_type::bit_count> battle_type_players{}; // 0 is no player

    const auto is_left_out = [&](const unit_id_t id) -> bool {
        return (choice == Unit_choice::no_sprites) && ((id == m_selected_unit) || m_animation.is_sliding(id));
    };
    const auto visit = [&](const int player, const unit_t type, const Unit_mode mode) -> void {
        const Unit_type& unit_type = tiles.get_unit_type(type);
        if (unit_type.city_size > 0) {
            city_tile = m_tile_renderer.get_single_unit_tile(player, type);
        }
        battle_type_players[unit_type.battle_type] = player + 1;
        are_all_hidden = are_all_hidden && (mode == Unit_mode::low);
        if (unit_count == 0) {
            first_player = player;
            first_type   = type;
            first_mode   = mode;
        }
        ++unit_count;
    };
    for (const Unit& unit : view.own_units) {
        if ((unit.location == position) && (unit.carrier == no_unit_id) && !is_left_out(unit.id)) {
            visit(unit.player, unit.type, unit.mode);
        }
    }
    for (const Enemy_unit& unit : view.enemy_units) {
        if ((unit.location == position) && !is_left_out(unit.id)) {
            visit(unit.player, unit.type, unit.mode);
        }
    }

    if (unit_count == 0) {
        return std::nullopt;
    }
    if (city_tile.has_value()) {
        return Hex_units{.unit_tile = city_tile.value(), .player = first_player, .is_city = true};
    }
    return Hex_units{
        .unit_tile = (unit_count == 1)
            ? m_tile_renderer.get_single_unit_tile(tiles, first_player, first_type, first_mode)
            : m_tile_renderer.get_multi_unit_tile(battle_type_players),
        .opacity   = are_all_hidden ? Unit_opacity::half : Unit_opacity::full,
        .player    = first_player
    };
}

} // namespace power_deluxe
