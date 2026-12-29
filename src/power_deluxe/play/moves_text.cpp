#include "moves_text.hpp"

#include "agent_advice.hpp"
#include "agent_format.hpp"
#include "building.hpp"
#include "combat.hpp"
#include "enemy_memory.hpp"
#include "movement.hpp"
#include "player_control.hpp"
#include "player_view.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <map>
#include <optional>
#include <utility>

namespace power_deluxe {

namespace {

constexpr std::size_t max_listed_targets = 6;
constexpr std::size_t max_listed_sites   = 4;
constexpr std::size_t max_listed_enemies = 4;
constexpr std::size_t max_units_in_hex   = 4;
constexpr std::size_t max_listed_cargo   = 8;

[[nodiscard]] auto describe_mode(const Unit_mode mode) -> const char*
{
    return (mode == Unit_mode::low) ? " hidden" : "";
}

// Chances that are not certain are never shown as 0 or 100
[[nodiscard]] auto to_percent(const double probability) -> std::string
{
    const double percent = 100.0 * probability;
    if ((percent > 0.0) && (percent < 1.0)) {
        return "<1%";
    }
    if ((percent < 100.0) && (percent > 99.0)) {
        return ">99%";
    }
    return fmt::format("{:.0f}%", percent);
}

}

Moves_text::Moves_text(const Tiles& tiles, const Agent_names& names)
    : m_tiles          {tiles}
    , m_names          {names}
    , m_odds_calculator{tiles}
    , m_routes         {tiles}
{
}

void Moves_text::prepare_state(const Player_control& control)
{
    m_state  = control.get_known_state();
    m_player = control.get_view()->player;
    if (m_state.current_player == m_player) {
        return;
    }
    if (m_state.current_player > m_player) {
        ++m_state.turn;
    }
    m_state.current_player = m_player;
    for (Unit& unit : m_state.units) {
        unit.move_points   = get_mode_values(m_tiles, unit).move_points;
        unit.shots_fired   = 0;
        unit.loading_count = 0;
    }
}

auto Moves_text::check(const Game_command& command) -> Command_result
{
    m_scratch = m_state;
    return try_command(m_tiles, m_scratch, m_player, command, m_events);
}

auto Moves_text::is_explored(const Tile_coordinate position) const -> bool
{
    return m_state.known_terrain[static_cast<std::size_t>(m_player)].is_known(position);
}

auto Moves_text::describe_hex(const Tile_coordinate position) const -> std::string
{
    return is_explored(position) ? m_names.get_terrain_type(m_tiles.get_terrain_from_tile(m_state.map.get_terrain_tile(position))) : "unexplored";
}

// Rule R7
auto Moves_text::describe_threat(const Unit& unit, const Tile_coordinate position) const -> std::string
{
    const int damage = get_max_terrain_damage(m_tiles, m_state, unit, position);
    return (damage > 0) ? fmt::format(", terrain takes 0-{} hp", damage) : std::string{};
}

auto Moves_text::describe_units(const Tile_coordinate position, const int player) const -> std::string
{
    std::string text;
    std::size_t count = 0;
    for (const Unit& unit : m_state.units) {
        if ((unit.location != position) || (unit.player == player) || (unit.carrier != no_unit_id)) {
            continue;
        }
        ++count;
        if (count <= max_units_in_hex) {
            text += fmt::format(
                "{}{} {} {}{}", text.empty() ? "" : ", ", to_unit_text(unit.id), m_names.get_unit_type(unit.type), to_player_text(unit.player), describe_mode(unit.mode)
            );
        }
    }
    return (count > max_units_in_hex) ? fmt::format("{} and {} more", text, count - max_units_in_hex) : text;
}

auto Moves_text::describe_way(const Unit& unit, const Tile_coordinate hex) -> std::string
{
    m_routes.find_route(hex, m_route);
    const int         turn_count = count_turns(m_tiles, m_state, unit, m_route.path);
    const char* const fuel        = m_route.progress.dry_hex.has_value() ? ", beyond its fuel" : m_route.can_return ? "" : ", no fuel to come back";
    return fmt::format(
        "goto {}, {}{}{}",
        to_text(hex), (turn_count == 1) ? std::string{"this turn"} : fmt::format("{} turns", turn_count), fuel,
        describe_way_damage(m_route.damage, unit.hit_points)
    );
}

auto Moves_text::describe_attack(const Attack_odds& odds) const -> std::string
{
    const int enemy_hit_points = m_tiles.get_unit_type(odds.duel.defender.type).hit_points;
    if (odds.duel.kind == Attack_kind::ranged) {
        return fmt::format(
            "a shot destroys {}, leaves hp{:.1f}/{}{}",
            to_percent(odds.defender_destroyed), odds.defender_left, enemy_hit_points,
            (odds.defender_count > 1) ? fmt::format(" of the strongest; it strikes all {}", odds.defender_count) : std::string{}
        );
    }
    if (odds.is_estimate) {
        return fmt::format(
            "your {} against {}: destroy all {}, lose all {}, production time lost: they {:.1f}, you {:.1f}",
            odds.attacker_count, odds.defender_count, to_percent(odds.defender_destroyed), to_percent(odds.attacker_destroyed), odds.defender_loss, odds.attacker_loss
        );
    }
    return fmt::format(
        "destroy {}, be destroyed {}, left: it hp{:.1f}/{}, you hp{:.1f}/{}",
        to_percent(odds.defender_destroyed), to_percent(odds.attacker_destroyed),
        odds.defender_left, enemy_hit_points, odds.attacker_left, m_tiles.get_unit_type(odds.duel.attacker.type).hit_points
    );
}

auto Moves_text::describe_worn_out(const Player_control& control, const Tile_coordinate position) const -> std::string
{
    const Unit* const city = find_city_unit(m_tiles, m_state, position);
    return ((city != nullptr) && (city->player != m_player) && control.get_enemy_memory().has_lost_all(m_tiles, city->id, city->type))
        ? fmt::format("; {} has {}", to_unit_text(city->id), describe_worn_city(m_tiles, city->type))
        : std::string{};
}

void Moves_text::write_city(const Unit& city, std::string& out_text)
{
    const int technology = get_usable_technology(m_state.players.at(static_cast<std::size_t>(m_player)).technology, m_state.parameters.technology_factor);
    std::string products;
    std::string stuck;
    std::string next_type;
    int         next_level = 0;
    for (unit_t type = 1; type < static_cast<unit_t>(m_tiles.get_unit_type_count()); ++type) {
        const Unit_type& unit_type = m_tiles.get_unit_type(type);
        if (!can_be_produced(unit_type)) {
            continue;
        }
        if (unit_type.tech_level > technology) {
            if (next_type.empty() || (unit_type.tech_level < next_level)) {
                next_type  = m_names.get_unit_type(type);
                next_level = unit_type.tech_level;
            }
            continue;
        }
        if (can_leave(m_tiles, m_state.map, unit_type, city.location)) {
            const int time = get_production_time(m_tiles, m_state.map, city, type, m_state.parameters.production_factor) - get_kept_progress(m_tiles, city, type);
            products += fmt::format("{}{} {}", products.empty() ? " " : ", ", m_names.get_unit_type(type), std::max(1, time));
        } else {
            stuck += " " + m_names.get_unit_type(type);
        }
    }
    out_text += fmt::format(
        "can make, and turns until the next one ({} turns of progress are done; another type loses half or all of them, which is counted here):{}\n",
        city.production_progress, products.empty() ? " nothing" : products
    );
    if (!stuck.empty()) {
        out_text += fmt::format(
            "not here, no neighbor hex takes them:{}\n", stuck
        );
    }
    if (!next_type.empty()) {
        out_text += fmt::format("next with technology {}: {} (you have {})\n", next_level, next_type, technology);
    }
}

void Moves_text::write_neighbors(const Player_control& control, const Unit& unit, std::string& out_text)
{
    const bool is_carried = unit.carrier != no_unit_id;
    out_text += "NEIGHBORS: direction hex terrain cost: what a step there does\n";
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const Tile_coordinate target  = m_state.map.neighbor(unit.location, direction);
        const std::string     enemies = describe_units(target, m_player);
        const Game_command    command = is_carried
            ? Game_command{Unload_command{.unit = unit.id, .target = target}}
            : Game_command{Move_command  {.unit = unit.id, .target = target}};
        const Command_result  result  = check(command);
        out_text += fmt::format(
            "{} {} {}", get_direction_name(direction), to_text(target), describe_hex(target)
        );
        if (is_explored(target)) {
            out_text += fmt::format(" {}", get_move_cost(m_tiles, m_state, unit, target));
        }
        out_text += ": ";
        Attack_odds odds;
        if (!is_carried && !enemies.empty() && m_odds_calculator.calculate(m_state, control.get_enemy_memory(), unit, target, Attack_kind::close, result, odds)) {
            const std::string refusal = (result == Command_result::ok) ? std::string{"attack"} : fmt::format("no attack now ({})", get_name(result));
            out_text += fmt::format("{} {}: {}{}\n", refusal, enemies, describe_attack(odds), describe_worn_out(control, target));
            continue;
        }
        if (result == Command_result::ok) {
            out_text += fmt::format("{}{}\n", is_carried ? "unload" : "move", describe_threat(unit, target));
            continue;
        }
        const std::string values = describe_values(m_tiles, m_names, m_state, m_player, command, result);
        const bool        is_new = (result == Command_result::battle_type_taken) || (result == Command_result::loading_limit_reached) || (result == Command_result::carrier_not_in_city);
        out_text += fmt::format("no, {}{}\n", get_name(result), (is_new && !values.empty()) ? fmt::format(" ({})", values) : std::string{});
    }
}

void Moves_text::write_fire(const Player_control& control, const Unit& unit, std::string& out_text)
{
    const Unit_type& type = m_tiles.get_unit_type(unit.type);
    if (!has_ranged_attack(type, unit.mode)) {
        return;
    }
    out_text += fmt::format("FIRE: range 2 to {}, shots left {} of {}", get_mode_values(type, unit.mode).range, get_shots_left(type, unit), type.ranged_attack_count_per_turn);
    if (type.ranged_attack_ammo > 0) {
        out_text += fmt::format(", ammo {} of {}", unit.ammunition, type.ranged_attack_ammo);
    }
    const Command_result now = check_fire(m_tiles, m_state, unit);
    if (now != Command_result::ok) {
        out_text += fmt::format(", not now: {}", get_name(now));
    }
    out_text += '\n';

    std::vector<Attack_odds> odds; // by what a shot is expected to destroy
    for (const Unit& enemy : m_state.units) {
        const bool is_target = (enemy.player != m_player) && is_in_firing_range(type, unit.mode, m_state.map.distance(unit.location, enemy.location));
        const bool is_listed = std::any_of(odds.begin(), odds.end(), [&enemy](const Attack_odds& other) -> bool { return other.target == enemy.location; });
        Attack_odds entry;
        if (is_target && !is_listed && m_odds_calculator.calculate(m_state, control.get_enemy_memory(), unit, enemy.location, Attack_kind::ranged, now, entry)) {
            odds.push_back(std::move(entry));
        }
    }
    std::stable_sort(odds.begin(), odds.end(), [](const Attack_odds& lhs, const Attack_odds& rhs) -> bool { return lhs.defender_loss > rhs.defender_loss; });
    for (std::size_t i = 0; i < std::min(odds.size(), max_listed_targets); ++i) {
        out_text += fmt::format(
            "fire {} {} {}: {}: {}{}\n",
            to_unit_text(unit.id), to_text(odds[i].target), get_offset(m_state.map, unit.location, odds[i].target), describe_units(odds[i].target, m_player), describe_attack(odds[i]),
            describe_worn_out(control, odds[i].target)
        );
    }
    if (odds.size() > max_listed_targets) {
        out_text += fmt::format("and {} more with less effect\n", odds.size() - max_listed_targets);
    }
    if (odds.empty()) {
        out_text += "no enemy in sight in range\n";
    }
    if (now == Command_result::ok) {
        write_terrain_fire(unit, out_text);
    }
}

// Rule R21: the nearest hex of each terrain that a shot can damage, the likeliest first
void Moves_text::write_terrain_fire(const Unit& unit, std::string& out_text) const
{
    class Target
    {
    public:
        Tile_coordinate hex;
        terrain_t       terrain{0};
        double          chance {0.0};
    };
    const Unit_type&             type = m_tiles.get_unit_type(unit.type);
    std::vector<Tile_coordinate> hexes; // nearest first
    find_other_fire_hexes(m_tiles, m_state, unit, hexes);
    std::vector<Target> targets;
    for (const Tile_coordinate hex : hexes) {
        const terrain_t terrain   = m_tiles.get_terrain_from_tile(m_state.map.get_terrain_tile(hex));
        const double    chance    = get_terrain_damage_chance(m_tiles, type, unit.experience, terrain);
        const bool      is_listed = std::any_of(
            targets.begin(), targets.end(),
            [this, terrain](const Target& other) -> bool { return m_names.get_terrain_type(other.terrain) == m_names.get_terrain_type(terrain); }
        );
        if ((chance > 0.0) && !is_listed) {
            targets.push_back(Target{.hex = hex, .terrain = terrain, .chance = chance});
        }
    }
    if (targets.empty()) {
        return;
    }
    std::stable_sort(targets.begin(), targets.end(), [](const Target& lhs, const Target& rhs) -> bool { return lhs.chance > rhs.chance; });
    std::string text;
    for (const Target& target : targets) {
        text += fmt::format(
            "{} {} at {} {} to {}", text.empty() ? "" : ",", m_names.get_terrain_type(target.terrain), to_text(target.hex), to_percent(target.chance),
            m_names.get_terrain_type(m_tiles.get_terrain_type(target.terrain).damaged_version)
        );
    }
    out_text += fmt::format("a shot where nobody is can damage terrain, the nearest of each kind:{}\n", text);
}

// Who can take the unit, and whom it can take
void Moves_text::write_cargo(const Unit& unit, std::string& out_text)
{
    const Unit_type& type = m_tiles.get_unit_type(unit.type);
    std::string      cargo;
    std::string      orders;
    std::size_t      order_count = 0;
    for (const Unit& other : m_state.units) {
        if ((other.player != m_player) || (other.id == unit.id)) {
            continue;
        }
        if (other.carrier == unit.id) {
            cargo += fmt::format(" {} {}", to_unit_text(other.id), m_names.get_unit_type(other.type));
            continue;
        }
        if (m_state.map.distance(other.location, unit.location) > 1) {
            continue;
        }
        const std::array<Load_command, 2> commands{Load_command{.carrier = other.id, .unit = unit.id}, Load_command{.carrier = unit.id, .unit = other.id}};
        for (const Load_command& command : commands) {
            if ((m_tiles.get_unit_type(m_state.find_unit(command.carrier)->type).cargo_space > 0) && (check(command) == Command_result::ok)) {
                ++order_count;
                orders += (order_count <= max_listed_cargo)
                    ? fmt::format("{}load {} {} ({})", orders.empty() ? " " : ", ", to_unit_text(command.carrier), to_unit_text(command.unit), m_names.get_unit_type(other.type))
                    : std::string{};
            }
        }
    }
    if (type.cargo_space > 0) {
        out_text += fmt::format("cargo {} of {}:{}\n", unit.cargo_used, type.cargo_space, cargo.empty() ? " none" : cargo);
    }
    if (!orders.empty()) {
        out_text += fmt::format("possible now:{}\n", orders);
    }
}

void Moves_text::write_capture(const Unit& unit, std::string& out_text)
{
    if (check(Capture_command{.unit = unit.id, .name = {}}) == Command_result::ok) {
        out_text += fmt::format("possible now: capture {} [name], which turns it into this city\n", to_unit_text(unit.id));
    }
}

void Moves_text::write_mode(const Unit& unit, std::string& out_text)
{
    const Unit_type& type = m_tiles.get_unit_type(unit.type);
    if (unit.mode == Unit_mode::low) {
        out_text += fmt::format("possible now: surface {}\n", to_unit_text(unit.id));
    } else if (check(Set_mode_command{.unit = unit.id, .mode = Unit_mode::low}) == Command_result::ok) {
        const Mode_values low = get_mode_values(type, Unit_mode::low);
        out_text += fmt::format(
            "possible now: hide {}, then mp{} vision {}, seen from {}, attack x{:.1f}, defense x{:.1f}\n",
            to_unit_text(unit.id), low.move_points, low.vision_range, low.visible_from_range, type.stealth_attack / 10.0, type.stealth_defense / 10.0
        );
    }
}

void Moves_text::write_buildings(const Unit& unit, std::string& out_text) const
{
    std::string text;
    for (const Building_info& info : get_buildings()) {
        if (check_build(m_tiles, m_state, unit, info.building) == Command_result::ok) {
            const int turns = get_build_turns(m_tiles.get_unit_type(unit.type), info.building, get_terrain_type_at(m_tiles, m_state.map, unit.location));
            text += fmt::format("{} {}", text.empty() ? "" : ",", info.name);
            text += (turns > 0) ? fmt::format(" ({} turn{})", turns, (turns == 1) ? "" : "s") : std::string{};
        }
    }
    if (can_build(m_tiles.get_unit_type(unit.type), Building::demolition) && (unit.carrier == no_unit_id)) {
        for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
            const Tile_coordinate neighbor = m_state.map.neighbor(unit.location, direction);
            if (m_state.map.contains(neighbor) && (check_build(m_tiles, m_state, unit, Building::demolition, neighbor) == Command_result::ok)) {
                text += fmt::format("{} demolition {}", text.empty() ? "" : ",", get_direction_name(direction));
            }
        }
    }
    if (!text.empty()) {
        out_text += fmt::format("possible now: build {} with one of:{}\n", to_unit_text(unit.id), text);
    }
}

void Moves_text::write_sites(const std::span<const City_site> sites, const Unit& unit, std::string& out_text)
{
    if (m_tiles.get_unit_type(unit.type).city_attack_modifier <= 0) {
        return;
    }
    std::vector<std::pair<Destination, const City_site*>> found;
    const City_site*                                      nearest_without_way = nullptr;
    for (const City_site& site : sites) {
        if (site.location == unit.location) {
            continue;
        }
        Destination                   destination{.hex = site.location, .target = site.location};
        const std::optional<uint64_t> weight = m_routes.get_weight(site.location);
        if (!describe_units(site.location, m_player).empty()) {
            if (!find_hex_next_to(site.location, destination)) {
                continue;
            }
        } else if (weight.has_value()) {
            destination.weight = weight.value();
        } else {
            const int distance = m_state.map.distance(unit.location, site.location);
            if ((nearest_without_way == nullptr) || (distance < m_state.map.distance(unit.location, nearest_without_way->location))) {
                nearest_without_way = &site;
            }
            continue;
        }
        found.emplace_back(destination, &site);
    }
    if (found.empty() && (nearest_without_way == nullptr)) {
        out_text += "CITIES TO TAKE: none known, explore\n";
        return;
    }
    using Found_site = std::pair<Destination, const City_site*>;
    std::stable_sort(found.begin(), found.end(), [](const Found_site& lhs, const Found_site& rhs) -> bool { return lhs.first.weight < rhs.first.weight; });
    out_text += "CITIES TO TAKE, nearest first\n";
    for (std::size_t i = 0; i < std::min(found.size(), max_listed_sites); ++i) {
        const City_site&  site  = *found[i].second;
        const std::string owner = (site.owner == City_site::unknown_owner) ? "owner unknown" : (site.owner == no_player) ? "free" : to_player_text(site.owner);
        const bool        is_held = found[i].first.hex != site.location; // the way leads to a hex beside it
        const std::string way     = (found[i].first.hex == unit.location) ? std::string{"next to you"} : describe_way(unit, found[i].first.hex);
        out_text += fmt::format("{} {} {}{}: {}\n", to_text(site.location), get_offset(m_state.map, unit.location, site.location), owner, is_held ? ", enemies in it" : "", way);
    }
    if (found.size() > max_listed_sites) {
        out_text += fmt::format("and {} more, see get_state\n", found.size() - max_listed_sites);
    }
    if (found.empty()) {
        const Tile_coordinate location = nearest_without_way->location;
        out_text += fmt::format("{} {}: no explored way\n", to_text(location), get_offset(m_state.map, unit.location, location));
    }
}

// The best hex beside the target that the unit can stop in
auto Moves_text::find_hex_next_to(const Tile_coordinate target, Destination& out_destination) -> bool
{
    bool is_found = false;
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const Tile_coordinate         hex     = m_state.map.neighbor(target, direction);
        const std::optional<uint64_t> weight  = m_routes.get_weight(hex);
        const bool                    is_free = weight.has_value() && ((weight.value() == 0) || (count_hex_units(m_state, hex) == 0) || has_own_city(m_tiles, m_state, m_player, hex));
        if (is_free && (!is_found || (weight.value() < out_destination.weight))) {
            out_destination.hex    = hex;
            out_destination.target = target;
            out_destination.weight = weight.value();
            is_found               = true;
        }
    }
    return is_found;
}

// Where the unit gets back what it has lost
void Moves_text::write_rest(const Unit& unit, std::string& out_text)
{
    const Unit_type& type    = m_tiles.get_unit_type(unit.type);
    const bool       is_full =
        (unit.hit_points >= type.hit_points) && (unit.terrain_defense >= type.terrain_defense) && (unit.fuel >= type.fuel) && (unit.ammunition >= type.ranged_attack_ammo);
    if (is_full) {
        return;
    }
    if (has_own_city(m_tiles, m_state, m_player, unit.location)) {
        out_text += "REST: it gets back more at the start of each turn here\n";
        return;
    }
    const Unit*             nearest = nullptr;
    std::optional<uint64_t> best;
    for (const Unit& city : m_state.units) {
        if ((city.player != m_player) || !is_city(m_tiles, city)) {
            continue;
        }
        const std::optional<uint64_t> weight = m_routes.get_weight(city.location);
        if (weight.has_value() && (!best.has_value() || (weight.value() < best.value()))) {
            nearest = &city;
            best    = weight;
        }
    }
    out_text += "REST, nearest own city: ";
    out_text += (nearest == nullptr)
        ? std::string{"no explored way to one\n"}
        : fmt::format("{} {}: {}\n", to_text(nearest->location), get_offset(m_state.map, unit.location, nearest->location), describe_way(unit, nearest->location));
}

void Moves_text::write_enemies(const Unit& unit, std::string& out_text)
{
    std::vector<std::pair<int, Tile_coordinate>> hexes; // by the distance
    for (const Unit& enemy : m_state.units) {
        const bool is_listed = std::any_of(hexes.begin(), hexes.end(), [&enemy](const std::pair<int, Tile_coordinate>& entry) -> bool { return entry.second == enemy.location; });
        if ((enemy.player != m_player) && !is_listed) {
            hexes.emplace_back(m_state.map.distance(unit.location, enemy.location), enemy.location);
        }
    }
    if (hexes.empty()) {
        out_text += "ENEMIES: none in sight\n";
        return;
    }
    std::stable_sort(hexes.begin(), hexes.end(), [](const std::pair<int, Tile_coordinate>& lhs, const std::pair<int, Tile_coordinate>& rhs) -> bool { return lhs.first < rhs.first; });
    out_text += "ENEMIES in sight, nearest first, and the way to a hex beside them\n";
    for (std::size_t i = 0; i < std::min(hexes.size(), max_listed_enemies); ++i) {
        const Tile_coordinate target = hexes[i].second;
        Destination           destination;
        out_text += fmt::format(
            "{} {} {}: {}\n",
            to_text(target), get_offset(m_state.map, unit.location, target), describe_units(target, m_player),
            (hexes[i].first == 1) ? "next to you" : find_hex_next_to(target, destination) ? describe_way(unit, destination.hex) : "no explored way"
        );
    }
    if (hexes.size() > max_listed_enemies) {
        out_text += fmt::format("and {} more hexes, see get_state\n", hexes.size() - max_listed_enemies);
    }
}

// In each direction the nearest hex that the unit can go to and that has an unexplored neighbor
void Moves_text::write_unexplored(const Unit& unit, std::string& out_text)
{
    std::array<std::optional<Destination>, direction_count> nearest;
    m_state.map.for_each_tile(
        [this, &unit, &nearest](const Tile_coordinate position) -> void {
            const std::optional<uint64_t> weight = m_routes.get_weight(position);
            if (!weight.has_value() || (position == unit.location) || (count_hex_units(m_state, position) > 0)) {
                return;
            }
            std::optional<Destination>& entry = nearest[static_cast<std::size_t>(get_direction(m_state.map, unit.location, position))];
            if (entry.has_value() && (entry.value().weight <= weight.value())) {
                return;
            }
            for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
                if (!is_explored(m_state.map.neighbor(position, direction))) {
                    entry = Destination{.hex = position, .target = position, .weight = weight.value()};
                    return;
                }
            }
        }
    );
    std::string text;
    for (const std::optional<Destination>& entry : nearest) {
        if (entry.has_value()) {
            text += fmt::format("{}: {}\n", get_offset(m_state.map, unit.location, entry.value().hex), describe_way(unit, entry.value().hex));
        }
    }
    out_text += text.empty() ? "EXPLORE: nothing unexplored that this unit can reach\n" : fmt::format("EXPLORE, the nearest edge of the unknown in each direction\n{}", text);
}

auto Moves_text::make(const Player_control& control, const std::span<const City_site> sites, const unit_id_t unit_id) -> std::string
{
    prepare_state(control);
    const Unit       unit = *m_state.find_unit(unit_id);
    const Unit_type& type = m_tiles.get_unit_type(unit.type);
    std::string      text = fmt::format(
        "{} {} at {} on {}, {}, xp{}", to_unit_text(unit.id), m_names.get_unit_type(unit.type), to_text(unit.location), describe_hex(unit.location),
        (unit.hit_points > 0) ? fmt::format("hp{}/{}", unit.hit_points, type.hit_points) : describe_worn_city(m_tiles, unit.type), unit.experience
    );
    if (!is_city(m_tiles, unit)) {
        text += fmt::format(", mp{}/{}", unit.move_points, get_mode_values(type, unit.mode).move_points);
    }
    if (unit.mode == Unit_mode::low) {
        text += ", hidden";
    }
    if (unit.building != Building::none) {
        text += fmt::format(", builds a {}, turns left {}", get_building_info(unit.building).name, unit.build_turns_left);
    }
    if (type.fuel > 0) {
        text += fmt::format(", fuel{}/{}", unit.fuel, type.fuel);
    }
    const std::optional<Tile_coordinate> order = control.get_orders().get_move_to(unit.id);
    if (order.has_value()) {
        text += fmt::format(", goto {}{}", to_text(order.value()), is_explored(order.value()) ? "" : "?");
    }
    if (unit.carrier != no_unit_id) {
        text += fmt::format(", in {}", to_unit_text(unit.carrier));
    }
    text += '\n';
    if (!control.is_own_turn()) {
        text += "It is not your turn. This is what it could do if your next turn began now.\n";
    }
    if (is_city(m_tiles, unit)) {
        write_city(unit, text);
        return text;
    }

    write_capture  (unit, text);
    write_mode     (unit, text);
    write_buildings(unit, text);
    write_neighbors(control, unit, text);
    write_cargo    (unit, text);
    if (unit.carrier != no_unit_id) {
        return text;
    }
    write_fire(control, unit, text);
    m_routes.start(m_state, unit, Path_mode::avoid_terrain_damage, Refuel_place::own_city_or_carrier); // as goto goes
    write_rest      (unit, text);
    write_sites     (sites, unit, text);
    write_enemies   (unit, text);
    write_unexplored(unit, text);
    return text;
}

auto Moves_text::look(const Player_control& control, const Tile_coordinate center, const int radius) const -> std::string
{
    const Player_view& view = *control.get_view();
    const Map&         map  = view.known_terrain.terrain;
    const auto         name = [this, &map](const Tile_coordinate position) -> const std::string& {
        return m_names.get_terrain_type(m_tiles.get_terrain_from_tile(map.get_terrain_tile(position)));
    };
    std::vector<Tile_coordinate> hexes; // by the distance
    map.hex_circle(
        center, 0, radius,
        [&map, &hexes](const Tile_coordinate position) -> void {
            if (std::find(hexes.begin(), hexes.end(), position) == hexes.end()) { // a small torus has a hex twice
                hexes.push_back(position);
            }
        }
    );

    std::map<std::string, std::vector<Tile_coordinate>> terrains;
    std::vector<Tile_coordinate>                        unexplored;
    for (const Tile_coordinate position : hexes) {
        if (view.known_terrain.is_known(position)) {
            terrains[name(position)].push_back(position);
        } else {
            unexplored.push_back(position);
        }
    }
    std::string text = fmt::format("{} hexes up to {} from {}; N2 is 2 hexes north of it\n", hexes.size(), radius, to_text(center));
    for (const Tile_coordinate position : hexes) {
        for (const Unit& unit : view.own_units) {
            if ((unit.location == position) && (unit.carrier == no_unit_id)) {
                text += fmt::format("{} {}: {} {} yours{}\n", to_text(position), get_offset(map, center, position), to_unit_text(unit.id), m_names.get_unit_type(unit.type), describe_mode(unit.mode));
            }
        }
        for (const Enemy_unit& enemy : view.enemy_units) {
            if (enemy.location == position) {
                text += fmt::format(
                    "{} {}: {} {} {}{}\n", to_text(position), get_offset(map, center, position), to_unit_text(enemy.id), m_names.get_unit_type(enemy.type),
                    to_player_text(enemy.player), describe_mode(enemy.mode)
                );
            }
        }
    }

    const std::string* most_common = nullptr;
    std::size_t        most_count  = 0;
    for (const std::pair<const std::string, std::vector<Tile_coordinate>>& entry : terrains) {
        if (entry.second.size() > most_count) {
            most_common = &entry.first;
            most_count  = entry.second.size();
        }
    }
    const auto add_hexes = [&map, &text, center](const std::vector<Tile_coordinate>& positions) -> void {
        for (const Tile_coordinate position : positions) {
            text += fmt::format(" {} {};", to_text(position), get_offset(map, center, position));
        }
        text.back() = '\n';
    };
    for (const std::pair<const std::string, std::vector<Tile_coordinate>>& entry : terrains) {
        if (&entry.first != most_common) {
            text += fmt::format("{}:", entry.first);
            add_hexes(entry.second);
        }
    }
    const std::size_t not_visible_count = static_cast<std::size_t>(
        std::count_if(hexes.begin(), hexes.end(), [&view](const Tile_coordinate position) -> bool { return !view.is_visible(position); })
    );
    if (unexplored.size() == hexes.size()) {
        return text + "nothing here is explored\n";
    }
    if (!unexplored.empty()) {
        std::array<int, direction_count> counts{};
        for (const Tile_coordinate position : unexplored) {
            ++counts[static_cast<std::size_t>(get_direction(map, center, position))];
        }
        text += fmt::format("unexplored: {} hexes,", unexplored.size());
        for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
            if (counts[static_cast<std::size_t>(direction)] > 0) {
                text += fmt::format(" {} {}", counts[static_cast<std::size_t>(direction)], get_direction_name(direction));
            }
        }
        text += '\n';
    }
    text += fmt::format("all other hexes: {}\n", *most_common);
    if (not_visible_count > unexplored.size()) {
        text += fmt::format("{} explored hexes are out of sight now: enemies there are not shown\n", not_visible_count - unexplored.size());
    }
    return text;
}

} // namespace power_deluxe
