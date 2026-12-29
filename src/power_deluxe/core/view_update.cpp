#include "view_update.hpp"

#include "building.hpp"
#include "combat.hpp"
#include "definitions.hpp"
#include "name_text.hpp"
#include "tile_shape.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <utility>

namespace power_deluxe {

namespace {

// Everyone in one hex strikes a city in every round (rule R8), also one without hit points while it is defended (rule R9)
constexpr int max_city_damage = battle_round_count * max_stack_size * max_strike_result;

class Value_range
{
public:
    [[nodiscard]] auto contains(const int value) const -> bool { return (value >= min_value) && (value <= max_value); }

    int min_value{0};
    int max_value{0};
};

// Both lists are in the order of the ids
template <typename T>
void compare_units(const std::vector<T>& before, const std::vector<T>& after, std::vector<T>& out_changed, std::vector<unit_id_t>& out_removed)
{
    typename std::vector<T>::const_iterator old_unit = before.begin();
    for (const T& unit : after) {
        while ((old_unit != before.end()) && (old_unit->id < unit.id)) {
            out_removed.push_back(old_unit->id);
            ++old_unit;
        }
        const bool is_old = (old_unit != before.end()) && (old_unit->id == unit.id);
        if (!is_old || !(*old_unit == unit)) {
            out_changed.push_back(unit);
        }
        if (is_old) {
            ++old_unit;
        }
    }
    for (; old_unit != before.end(); ++old_unit) {
        out_removed.push_back(old_unit->id);
    }
}

template <typename Units>
[[nodiscard]] auto find_position(Units& units, const unit_id_t id) -> decltype(units.begin())
{
    using Unit_class = typename Units::value_type;
    return std::lower_bound(
        units.begin(),
        units.end(),
        id,
        [](const Unit_class& unit, const unit_id_t value) -> bool { return unit.id < value; }
    );
}

template <typename T>
void change_units(std::vector<T>& units, const std::vector<T>& changed, const std::vector<unit_id_t>& removed)
{
    for (const unit_id_t id : removed) {
        const typename std::vector<T>::iterator i = find_position(units, id);
        if ((i != units.end()) && (i->id == id)) {
            units.erase(i);
        }
    }
    for (const T& unit : changed) {
        const typename std::vector<T>::iterator i = find_position(units, unit.id);
        if ((i != units.end()) && (i->id == unit.id)) {
            *i = unit;
        } else {
            units.insert(i, unit);
        }
    }
}

class Update_check
{
public:
    [[nodiscard]] auto is_player(const int player) const -> bool
    {
        return (player >= 0) && (player < static_cast<int>(view.players.size()));
    }

    [[nodiscard]] auto is_player_or_none(const int player) const -> bool
    {
        return (player == no_player) || is_player(player);
    }

    [[nodiscard]] auto is_on_map(const Tile_coordinate position) const -> bool
    {
        return view.known_terrain.terrain.contains(position);
    }

    [[nodiscard]] auto is_unit_type(const unit_t type) const -> bool
    {
        return (type >= 0) && (type < static_cast<unit_t>(tiles.get_unit_type_count()));
    }

    [[nodiscard]] auto is_valid_mode(const unit_t type, const Unit_mode mode) const -> bool
    {
        return (mode == Unit_mode::normal) || has_low_mode(tiles.get_unit_type(type));
    }

    [[nodiscard]] static auto is_within(const int value, const int min_value, const int max_value) -> bool
    {
        return (value >= min_value) && (value <= max_value);
    }

    // Rule R9: only a city stays when it has no hit points left
    [[nodiscard]] static auto has_valid_hit_points(const int hit_points, const Unit_type& unit_type) -> bool
    {
        return is_within(hit_points, (unit_type.city_size > 0) ? lowest_hit_points : 1, unit_type.hit_points);
    }

    [[nodiscard]] auto is_valid(const Unit& unit) const -> bool
    {
        return
            (unit.id != no_unit_id) &&
            (unit.player == view.player) &&
            is_unit_type(unit.type) &&
            is_unit_type(unit.production) &&
            is_on_map(unit.location) &&
            is_valid_city_name(unit.name) &&
            is_valid_mode(unit.type, unit.mode) &&
            ((unit.mode == Unit_mode::normal) || (unit.carrier == no_unit_id)) &&
            has_valid_building(unit) &&
            has_valid_condition(unit, tiles.get_unit_type(unit.type)) &&
            is_within(unit.pause_turns_left, 0, is_city(tiles, unit) ? max_pause_turn_count : 0) &&
            is_within(unit.production_progress, 0, turn); // a city makes 1 in each turn
    }

    [[nodiscard]] auto has_valid_building(const Unit& unit) const -> bool
    {
        if (unit.building == Building::none) {
            return unit.build_turns_left == 0;
        }
        const Building_info& info = get_building_info(unit.building);
        return
            can_build(tiles.get_unit_type(unit.type), unit.building) &&
            (unit.carrier == no_unit_id) &&
            is_within(unit.build_turns_left, 1, std::max(info.turns, info.rough_turns));
    }

    // The client runs the rules on these, and the random draws of a fight or a move take no value out of range
    [[nodiscard]] static auto has_valid_condition(const Unit& unit, const Unit_type& unit_type) -> bool
    {
        return
            is_within(unit.experience,          0,           max_experience) &&
            has_valid_hit_points(unit.hit_points, unit_type) &&
            is_within(unit.terrain_defense,     0,           unit_type.terrain_defense) &&
            is_within(unit.fuel,                0,           unit_type.fuel) &&
            is_within(unit.move_points,         0,           get_mode_values(unit_type, unit.mode).move_points) &&
            is_within(unit.ammunition,          0,           unit_type.ranged_attack_ammo) &&
            is_within(unit.shots_fired,         0,           unit_type.ranged_attack_count_per_turn) &&
            is_within(unit.cargo_used,          0,           unit_type.cargo_space) &&
            is_within(unit.loading_count,       0,           unit_type.cargo_load_count_per_turn);
    }

    [[nodiscard]] auto is_valid(const Enemy_unit& unit) const -> bool
    {
        return
            (unit.id != no_unit_id) &&
            is_player(unit.player) &&
            (unit.player != view.player) &&
            is_unit_type(unit.type) &&
            is_valid_mode(unit.type, unit.mode) &&
            (unit.hit_points.has_value() == (view.parameters.enemy_health == Enemy_health::shown)) &&
            (!unit.hit_points.has_value() || has_valid_hit_points(unit.hit_points.value(), tiles.get_unit_type(unit.type))) &&
            is_on_map(unit.location);
    }

    // Of Known_event::amount, for a valid unit type; without a default, so that a new type has to be added here
    [[nodiscard]] auto get_amount_range(const Event_type type, const Unit_type& unit_type) const -> Value_range
    {
        switch (type) {
            case Event_type::attack:              return {};
            case Event_type::unit_damaged:        return {0, (unit_type.city_size > 0) ? max_city_damage : (unit_type.hit_points - 1)}; // it is told of those that are left
            case Event_type::unit_destroyed:      return {};
            case Event_type::city_captured:       return {};
            case Event_type::production_finished: return {};
            case Event_type::player_eliminated:   return {};
            case Event_type::game_won:            return {};
            case Event_type::ranged_attack:       return {};
            case Event_type::building_finished:   return {1, building_count};
            case Event_type::building_ended:      return {1, building_count};
            case Event_type::terrain_damaged:     return {0, static_cast<int>(tiles.get_terrain_type_count()) - 1};
        }
        return {};
    }

    [[nodiscard]] auto is_valid(const Known_event& event) const -> bool
    {
        // Only who attacks or damages terrain can be unknown, and then its unit and its place are too
        const bool is_unseen_attack = is_battle(event.type) && (event.player == no_player) && (event.unit == no_unit_id) && !event.location.has_value();
        const bool is_unseen_shot   = (event.type == Event_type::terrain_damaged) && (event.player == no_player) && (event.unit == no_unit_id);
        return
            (is_player(event.player) || is_unseen_attack || is_unseen_shot) &&
            ((event.type != Event_type::terrain_damaged) || event.location.has_value()) &&
            is_player_or_none(event.other_player) &&
            is_unit_type(event.unit_type) &&
            get_amount_range(event.type, tiles.get_unit_type(event.unit_type)).contains(event.amount) &&
            (!event.location.has_value() || is_on_map(event.location.value())) &&
            (!event.other_location.has_value() || is_on_map(event.other_location.value())) &&
            has_valid_battle(event);
    }

    [[nodiscard]] auto has_valid_battle(const Known_event& event) const -> bool
    {
        if (!is_battle(event.type)) {
            return event.participants.empty() && event.strikes.empty();
        }
        const int  participant_count    = static_cast<int>(event.participants.size());
        const auto is_valid_participant = [this, &event](const Battle_participant& participant) -> bool {
            const bool is_attacker = participant.side == Battle_side_index::attacker;
            return
                (participant.unit != no_unit_id) &&
                is_unit_type(participant.unit_type) &&
                is_player(is_attacker ? event.player : event.other_player) &&
                (is_attacker ? event.location : event.other_location).has_value();
        };
        const auto is_valid_strike = [&event, participant_count](const Strike& strike) -> bool {
            if (
                !is_within(strike.target,  0,                  participant_count - 1) ||
                !is_within(strike.striker, unseen_participant, participant_count - 1) ||
                !is_within(strike.damage,  unknown_damage,     max_strike_result)
            ) {
                return false;
            }
            return (strike.striker == unseen_participant) || (event.participants[strike.striker].side != event.participants[strike.target].side);
        };
        return
            (participant_count <= max_battle_participant_count) &&
            (event.strikes.size() <= static_cast<std::size_t>(max_strike_count)) &&
            std::all_of(event.participants.begin(), event.participants.end(), is_valid_participant) &&
            std::all_of(event.strikes     .begin(), event.strikes     .end(), is_valid_strike);
    }

    // make_view_update() names each hex, unit and place once
    [[nodiscard]] auto has_valid_sizes(const View_update& update) const -> bool
    {
        const std::size_t hex_count    = view.known_terrain.known.size();
        std::size_t       strike_count = 0;
        for (const Known_event& event : update.events) {
            strike_count += event.strikes.size();
        }
        return
            (update.terrain            .size() <= hex_count) &&
            (update.shown              .size() <= hex_count) &&
            (update.hidden             .size() <= hex_count) &&
            (update.own_units          .size() <= static_cast<std::size_t>(max_unit_count)) &&
            (update.enemy_units        .size() <= (static_cast<std::size_t>(max_unit_count) * view.players.size())) &&
            (update.removed_own_units  .size() <= view.own_units  .size()) &&
            (update.removed_enemy_units.size() <= view.enemy_units.size()) &&
            (update.eliminated_players .size() <= view.players    .size()) &&
            (update.city_names         .size() <= static_cast<std::size_t>(max_city_count)) &&
            (update.events             .size() <= max_view_event_count) &&
            (strike_count                      <= max_view_strike_count);
    }

    // All of them with the winner, and none before
    [[nodiscard]] auto has_valid_counts(const View_update& update) const -> bool
    {
        return
            (update.player_counts.size() == ((update.winner != no_player) ? view.players.size() : std::size_t{0})) &&
            std::all_of(
                update.player_counts.begin(),
                update.player_counts.end(),
                [](const Player_count& count) -> bool { return is_within(count.cities, 0, max_unit_count) && is_within(count.units, 0, max_unit_count); }
            );
    }

    [[nodiscard]] auto is_valid(const Terrain_change& change) const -> bool
    {
        return is_on_map(change.position) && tiles.is_terrain_tile(change.terrain_tile);
    }

    [[nodiscard]] auto is_valid(const City_name& city_name) const -> bool
    {
        return
            is_on_map(city_name.location) &&
            !city_name.name.empty() &&
            is_valid_city_name(city_name.name);
    }

    // In order and each place once
    [[nodiscard]] auto has_valid_city_names(const View_update& update) const -> bool
    {
        const std::vector<City_name>& known     = view.known_terrain.city_names;
        const std::ptrdiff_t          new_count = std::count_if(
            update.city_names.begin(),
            update.city_names.end(),
            [&known](const City_name& city_name) -> bool { return find_city_name(known, city_name.location) == nullptr; }
        );
        return
            ((known.size() + static_cast<std::size_t>(new_count)) <= static_cast<std::size_t>(max_city_count)) &&
            are_valid(update.city_names) &&
            (std::adjacent_find(
                update.city_names.begin(),
                update.city_names.end(),
                [](const City_name& lhs, const City_name& rhs) -> bool { return !is_location_before(lhs.location, rhs.location); }
            ) == update.city_names.end());
    }

    [[nodiscard]] auto is_valid(const Tile_coordinate position) const -> bool
    {
        return is_on_map(position);
    }

    template <typename T>
    [[nodiscard]] auto are_valid(const std::vector<T>& items) const -> bool
    {
        return std::all_of(items.begin(), items.end(), [this](const T& item) -> bool { return is_valid(item); });
    }

    const Tiles&       tiles;
    const Player_view& view;
    int                turn; // of the update
};

// What the units must have in common after an update; each is valid by itself, and the lists are in the order of the ids
class Unit_list_check
{
public:
    [[nodiscard]] auto is_valid() const -> bool
    {
        return
            (own_units.size() <= static_cast<std::size_t>(max_unit_count)) &&
            has_valid_enemy_counts() &&
            has_valid_stacks() &&
            std::all_of(own_units  .begin(), own_units  .end(), [this](const Unit&       unit) -> bool { return has_valid_carrier(unit); }) &&
            std::all_of(enemy_units.begin(), enemy_units.end(), [this](const Enemy_unit& unit) -> bool { return is_apart(unit); });
    }

private:
    [[nodiscard]] auto has_valid_enemy_counts() const -> bool
    {
        for (int player = 0; player < player_count; ++player) {
            const std::ptrdiff_t count = std::count_if(
                enemy_units.begin(), enemy_units.end(), [player](const Enemy_unit& unit) -> bool { return unit.player == player; }
            );
            if (count > max_unit_count) {
                return false;
            }
        }
        return true;
    }

    // Cargo is not in the way of anyone, and the cargo of an enemy is not seen
    [[nodiscard]] auto has_valid_stacks() const -> bool
    {
        std::vector<Tile_coordinate> locations;
        locations.reserve(own_units.size() + enemy_units.size());
        for (const Unit& unit : own_units) {
            if (unit.carrier == no_unit_id) {
                locations.push_back(unit.location);
            }
        }
        for (const Enemy_unit& unit : enemy_units) {
            locations.push_back(unit.location);
        }
        std::sort(locations.begin(), locations.end(), is_location_before);
        constexpr std::size_t stack_size = static_cast<std::size_t>(max_stack_size);
        for (std::size_t i = stack_size; i < locations.size(); ++i) {
            if (locations[i] == locations[i - stack_size]) {
                return false;
            }
        }
        return true;
    }

    [[nodiscard]] auto find_own(const unit_id_t id) const -> const Unit*
    {
        const std::vector<Unit>::const_iterator i = find_position(own_units, id);
        return ((i != own_units.end()) && (i->id == id)) ? &*i : nullptr;
    }

    [[nodiscard]] auto has_valid_carrier(const Unit& unit) const -> bool
    {
        if (unit.carrier == no_unit_id) {
            return true;
        }
        const Unit* const carrier = find_own(unit.carrier);
        return
            (carrier != nullptr) &&
            (carrier->location == unit.location) &&
            ((tiles.get_unit_type(carrier->type).cargo_types & tiles.get_unit_type(unit.type).move_type_bits) != 0u) &&
            !is_in_circle(unit);
    }

    // Whether the carriers of the unit never end; a missing one fails at the unit it carries
    [[nodiscard]] auto is_in_circle(const Unit& unit) const -> bool
    {
        const Unit* carrier = &unit;
        for (std::size_t i = 0; i <= own_units.size(); ++i) {
            carrier = find_own(carrier->carrier);
            if (carrier == nullptr) {
                return false;
            }
        }
        return true;
    }

    // No unit has two owners, and no hex units of the player and of another one
    [[nodiscard]] auto is_apart(const Enemy_unit& enemy) const -> bool
    {
        return std::none_of(
            own_units.begin(),
            own_units.end(),
            [&enemy](const Unit& unit) -> bool { return (unit.id == enemy.id) || (unit.location == enemy.location); }
        );
    }

public:
    const Tiles&                   tiles;
    const std::vector<Unit>&       own_units;
    const std::vector<Enemy_unit>& enemy_units;
    int                            player_count;
};

}

auto make_view_update(const Player_view& before, const Player_view& after, View_update& out_update) -> View_change
{
    out_update.turn           = after.turn;
    out_update.current_player = after.current_player;
    out_update.winner         = after.winner;
    out_update.technology     = after.technology;
    out_update.eliminated_players .clear();
    out_update.terrain            .clear();
    out_update.shown              .clear();
    out_update.hidden             .clear();
    out_update.own_units          .clear();
    out_update.removed_own_units  .clear();
    out_update.enemy_units        .clear();
    out_update.removed_enemy_units.clear();
    out_update.city_names         .clear();
    out_update.events        = after.events;
    out_update.player_counts = after.player_counts;

    for (std::size_t player = 0; player < after.players.size(); ++player) {
        if (after.players[player].eliminated) {
            out_update.eliminated_players.push_back(static_cast<int>(player));
        }
    }
    for (const City_name& city_name : after.known_terrain.city_names) {
        const std::string* const old_name = find_city_name(before.known_terrain.city_names, city_name.location);
        if ((old_name == nullptr) || (*old_name != city_name.name)) {
            out_update.city_names.push_back(city_name);
        }
    }
    const Map& terrain = after.known_terrain.terrain;
    for (coordinate_t y = 0; y < terrain.height(); ++y) {
        for (coordinate_t x = 0; x < terrain.width(); ++x) {
            const Tile_coordinate position{x, y};
            const std::size_t     index = after.get_tile_index(position);
            if (
                after.known_terrain.known[index] &&
                (!before.known_terrain.known[index] || (before.known_terrain.terrain.get_terrain_tile(position) != terrain.get_terrain_tile(position)))
            ) {
                out_update.terrain.push_back(Terrain_change{.position = position, .terrain_tile = terrain.get_terrain_tile(position)});
            }
            if (after.visible[index] != before.visible[index]) {
                (after.visible[index] ? out_update.shown : out_update.hidden).push_back(position);
            }
        }
    }
    compare_units(before.own_units,   after.own_units,   out_update.own_units,   out_update.removed_own_units);
    compare_units(before.enemy_units, after.enemy_units, out_update.enemy_units, out_update.removed_enemy_units);

    const bool is_same =
        (before.turn           == after.turn) &&
        (before.current_player == after.current_player) &&
        (before.winner         == after.winner) &&
        (before.technology     == after.technology) &&
        (before.players        == after.players) &&
        (before.player_counts  == after.player_counts) &&
        out_update.terrain            .empty() &&
        out_update.shown              .empty() &&
        out_update.hidden             .empty() &&
        out_update.own_units          .empty() &&
        out_update.removed_own_units  .empty() &&
        out_update.enemy_units        .empty() &&
        out_update.removed_enemy_units.empty() &&
        out_update.city_names         .empty() &&
        out_update.events             .empty();
    return is_same ? View_change::none : View_change::changed;
}

auto apply_view_update(const Tiles& tiles, const View_update& update, Player_view& view) -> View_update_result
{
    const Update_check check{.tiles = tiles, .view = view, .turn = update.turn};
    const bool is_valid =
        check.has_valid_sizes(update) &&
        Update_check::is_within(update.turn,       1, highest_turn) &&
        Update_check::is_within(update.technology, 0, view.parameters.starting_technology + update.turn) && // 1 more for each turn that the player ended
        check.is_player(update.current_player) &&
        check.is_player_or_none(update.winner) &&
        check.has_valid_counts(update) &&
        std::all_of(
            update.eliminated_players.begin(),
            update.eliminated_players.end(),
            [&check](const int player) -> bool { return check.is_player(player); }
        ) &&
        check.are_valid(update.terrain) &&
        check.are_valid(update.shown) &&
        check.are_valid(update.hidden) &&
        check.are_valid(update.own_units) &&
        check.are_valid(update.enemy_units) &&
        check.are_valid(update.events) &&
        check.has_valid_city_names(update) &&
        std::all_of(
            update.removed_own_units.begin(),
            update.removed_own_units.end(),
            [&view](const unit_id_t id) -> bool { return view.find_own_unit(id) != nullptr; }
        ) &&
        std::all_of(
            update.removed_enemy_units.begin(),
            update.removed_enemy_units.end(),
            [&view](const unit_id_t id) -> bool { return view.find_enemy_unit(id) != nullptr; }
        );
    if (!is_valid) {
        return View_update_result::does_not_fit;
    }
    std::vector<Unit>       own_units   = view.own_units;
    std::vector<Enemy_unit> enemy_units = view.enemy_units;
    change_units(own_units,   update.own_units,   update.removed_own_units);
    change_units(enemy_units, update.enemy_units, update.removed_enemy_units);
    const Unit_list_check list_check{.tiles = tiles, .own_units = own_units, .enemy_units = enemy_units, .player_count = static_cast<int>(view.players.size())};
    if (!list_check.is_valid()) {
        return View_update_result::does_not_fit;
    }

    view.turn           = update.turn;
    view.current_player = update.current_player;
    view.winner         = update.winner;
    view.technology     = update.technology;
    for (Public_player& player : view.players) {
        player.eliminated = false;
    }
    for (const int player : update.eliminated_players) {
        view.players[player].eliminated = true;
    }
    for (const Terrain_change& change : update.terrain) {
        view.known_terrain.learn(change.position, change.terrain_tile);
    }
    for (const Tile_coordinate position : update.shown) {
        view.visible[view.get_tile_index(position)] = true;
    }
    for (const Tile_coordinate position : update.hidden) {
        view.visible[view.get_tile_index(position)] = false;
    }
    view.own_units   = std::move(own_units);
    view.enemy_units = std::move(enemy_units);
    for (const City_name& city_name : update.city_names) {
        set_city_name(view.known_terrain.city_names, city_name);
    }
    view.events        = update.events;
    view.player_counts = update.player_counts;
    return View_update_result::ok;
}

} // namespace power_deluxe
