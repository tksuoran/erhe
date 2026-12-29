#include "game_fixture.hpp"
#include "random_game.hpp"

#include "bot.hpp"
#include "bot_style.hpp"
#include "building.hpp"
#include "game_recording.hpp"
#include "game_rules.hpp"
#include "generated_map.hpp"
#include "islands.hpp"
#include "player_view.hpp"
#include "rule_helpers.hpp"
#include "replay.hpp"
#include "state_hash.hpp"
#include "vision.hpp"
#include "stream.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace power_deluxe::test {

namespace {

constexpr int small_turn_limit   = 150;
constexpr int shipped_turn_limit = 40;

// How often a player used what a bot can leave out
class Feature_uses
{
public:
    void add(const Feature_uses& other)
    {
        hide_count           += other.hide_count;
        rise_count           += other.rise_count;
        disband_count        += other.disband_count;
        terrain_shot_count   += other.terrain_shot_count;
        terrain_damage_count += other.terrain_damage_count;
        blind_shot_count     += other.blind_shot_count;
        low_attack_count     += other.low_attack_count;
        product_change_count += other.product_change_count;
        boarding_count       += other.boarding_count;
        take_off_count       += other.take_off_count;
        lost_progress        += other.lost_progress;
        for (std::size_t i = 0; i < built_counts.size(); ++i) {
            begun_counts[i] += other.begun_counts[i];
            built_counts[i] += other.built_counts[i];
        }
        for (std::size_t mode = 0; mode < 2; ++mode) {
            covered_counts [mode] += other.covered_counts [mode];
            survivor_counts[mode] += other.survivor_counts[mode];
        }
    }

    int hide_count          {0};
    int rise_count          {0};
    int disband_count       {0};
    int terrain_shot_count  {0};
    int terrain_damage_count{0};
    int blind_shot_count    {0}; // at a unit that the player does not see
    int low_attack_count    {0}; // and shots
    int boarding_count      {0}; // aircraft that went aboard a ship
    int take_off_count      {0}; // aircraft that left a ship
    int product_change_count{0}; // of a city that made something
    int lost_progress       {0}; // by those changes (rule R6)

    std::array<int, building_count + 1> begun_counts{}; // by Building, and what is there at once
    std::array<int, building_count + 1> built_counts{};

    // By Unit_mode: units on terrain where they can be low with an enemy unit nearby at the end of a round, and those that live 3 turns later
    std::array<int, 2> covered_counts {};
    std::array<int, 2> survivor_counts{};
};

class Covered_unit
{
public:
    unit_id_t unit  {no_unit_id};
    int       player{0};
    int       turn  {0};
    Unit_mode mode  {Unit_mode::normal};
};

// One attack or shot of a game: the share of the full hit points that each side lost, destroyed units counting their full hit points
class Battle_record
{
public:
    unit_t attacker_type{0};
    unit_t defender_type{0}; // the defender with the most hit points
    bool   is_ranged    {false};
    bool   has_city     {false};
    double attacker_loss{0.0};
    double defender_loss{0.0};
    double main_loss    {0.0}; // of the defender with the most hit points alone
};

class Bot_game
{
public:
    std::vector<Battle_record> battles;
    std::array<std::map<unit_t, int>, max_player_count> lost; // destroyed by attacks and shots, for each player
    int                     winner       {no_player};
    int                     turn         {0};
    int                     refused_count{0};
    Game_recording          recording;
    std::vector<uint64_t>   hashes;        // of every 50th position
    Game_state              final_state;
    std::array<double, max_player_count>                decide_times {}; // milliseconds in next_command(), for each player
    std::array<int, max_player_count>                   decide_counts{};
    std::array<std::map<unit_t, int>, max_player_count> built;           // for each player
    std::array<int, max_player_count>                   terrain_losses{}; // units, for each player
    std::array<int, max_player_count>                   fuel_losses   {};
    std::array<int, max_player_count>                   stuck_counts  {}; // ships without fuel at the end
    std::array<Feature_uses, max_player_count>          uses;
    int                                                 contact_turn  {0}; // when a player first saw a unit or city of another
    int                                                 contact_player{no_player}; // who saw it
    std::array<int, max_player_count>                   early_cities  {}; // at the start of the first turn with attacks
    std::array<Siege_counts, max_player_count>          sieges;
    std::array<int, max_player_count>                   seen_sieges{}; // groups that an enemy saw while they gathered
    std::array<int, max_player_count>                   seen_at_gather{}; // of these, the groups seen at their gathering place
    std::array<Scout_counts, max_player_count>          scouts;
    std::vector<std::array<int, max_player_count>>      city_history;         // at the start of every 10th turn, from turn 0
    std::array<int, max_player_count>                   first_attack_turns{}; // 0 for none
    std::array<int, max_player_count>                   attack_counts{};      // attacks and shots
    std::array<double, max_player_count>                longest_decide_times{}; // milliseconds
};

constexpr int covered_distance = 4;
constexpr int covered_turns    = 3;

void add_covered_units(const Game_state& state, const int player, std::vector<Covered_unit>& covered_units)
{
    for (const Unit& unit : state.units) {
        if ((unit.player != player) || (unit.carrier != no_unit_id) || !can_be_low(get_tiles().get_unit_type(unit.type), get_terrain_type_at(get_tiles(), state.map, unit.location))) {
            continue;
        }
        const bool has_enemy = std::any_of(
            state.units.begin(), state.units.end(),
            [&state, &unit](const Unit& other) -> bool {
                return (other.player != unit.player) && !is_city(get_tiles(), other) && (state.map.distance(unit.location, other.location) <= covered_distance);
            }
        );
        if (has_enemy) {
            covered_units.push_back(Covered_unit{.unit = unit.id, .player = player, .turn = state.turn, .mode = unit.mode});
        }
    }
}

void count_survivors(const Game_state& state, std::vector<Covered_unit>& covered_units, std::array<Feature_uses, max_player_count>& uses)
{
    std::erase_if(
        covered_units,
        [&state, &uses](const Covered_unit& covered) -> bool {
            if ((state.turn - covered.turn) < covered_turns) {
                return false;
            }
            Feature_uses& player_uses = uses[static_cast<std::size_t>(covered.player)];
            player_uses.covered_counts [static_cast<std::size_t>(covered.mode)] += 1;
            player_uses.survivor_counts[static_cast<std::size_t>(covered.mode)] += (state.find_unit(covered.unit) != nullptr) ? 1 : 0;
            return true;
        }
    );
}

void count_use(const Game_state& state, const Player_view& view, const Game_command& command, Feature_uses& uses)
{
    const auto has_enemy = [&state, &view](const Tile_coordinate position) -> bool {
        return std::any_of(state.units.begin(), state.units.end(), [&view, position](const Unit& unit) -> bool { return (unit.player != view.player) && (unit.location == position); });
    };
    const auto count_attack = [&state, &uses](const unit_id_t unit) -> void { uses.low_attack_count += (state.find_unit(unit)->mode == Unit_mode::low) ? 1 : 0; };
    if (const Set_mode_command* mode = std::get_if<Set_mode_command>(&command)) {
        uses.hide_count += (mode->mode == Unit_mode::low)    ? 1 : 0;
        uses.rise_count += (mode->mode == Unit_mode::normal) ? 1 : 0;
    } else if (const Build_command* build = std::get_if<Build_command>(&command)) {
        ++uses.begun_counts[static_cast<std::size_t>(build->building)];
    } else if (const Set_production_command* production = std::get_if<Set_production_command>(&command)) {
        const Unit* const city = state.find_unit(production->city);
        if ((city != nullptr) && (city->production != Unit_none)) {
            ++uses.product_change_count;
            uses.lost_progress += city->production_progress - get_kept_progress(get_tiles(), *city, production->type);
        }
    } else if (const Load_command* load = std::get_if<Load_command>(&command)) {
        const Unit* const carrier = state.find_unit(load->carrier);
        const Unit* const unit    = state.find_unit(load->unit);
        const bool        is_base = (carrier != nullptr) && (unit != nullptr) && !is_aircraft(get_tiles().get_unit_type(carrier->type)) && is_aircraft(get_tiles().get_unit_type(unit->type));
        uses.boarding_count += is_base ? 1 : 0;
    } else if (const Unload_command* unload = std::get_if<Unload_command>(&command)) {
        const Unit* const unit    = state.find_unit(unload->unit);
        const Unit* const carrier = (unit != nullptr) ? state.find_unit(unit->carrier) : nullptr;
        const bool        is_base = (carrier != nullptr) && !is_aircraft(get_tiles().get_unit_type(carrier->type)) && is_aircraft(get_tiles().get_unit_type(unit->type));
        uses.take_off_count += is_base ? 1 : 0;
    } else if (std::holds_alternative<Disband_command>(command)) {
        ++uses.disband_count;
    } else if (const Move_command* move = std::get_if<Move_command>(&command)) {
        if (has_enemy(move->target)) {
            count_attack(move->unit);
        }
    } else if (const Ranged_attack_command* shot = std::get_if<Ranged_attack_command>(&command)) {
        const bool is_seen = std::any_of(view.enemy_units.begin(), view.enemy_units.end(), [shot](const Enemy_unit& enemy) -> bool { return enemy.location == shot->target; });
        uses.terrain_shot_count += has_enemy(shot->target) ? 0 : 1;
        uses.blind_shot_count   += (has_enemy(shot->target) && !is_seen) ? 1 : 0;
        count_attack(shot->unit);
    }
}

// Units that each player has from the start
class Crowd
{
public:
    unit_t type {0};
    int    count{0};
};

void add_crowd(const Crowd& crowd, Game_state& state)
{
    const Unit_type& type = get_tiles().get_unit_type(crowd.type);
    for (int player = 0; player < state.get_player_count(); ++player) {
        const Tile_coordinate center = std::find_if(state.units.begin(), state.units.end(), [player](const Unit& unit) -> bool { return unit.player == player; })->location;
        int                   count  = 0;
        for (int radius = 1; (count < crowd.count) && (radius < 15); ++radius) {
            state.map.hex_circle(
                center, radius, radius,
                [&crowd, &type, &state, &count, player](const Tile_coordinate position) -> void {
                    const Terrain_type& terrain   = get_terrain_type_at(get_tiles(), state.map, position);
                    const bool          can_stand = ((terrain.move_type_allow_mask & type.move_type_bits) != 0u) && (terrain.threat <= type.terrain_defense); // and can leave
                    if ((count < crowd.count) && can_stand && !is_city_terrain(get_tiles(), state.map, position) && (count_hex_units(state, position) == 0)) {
                        state.add_unit(get_tiles(), player, crowd.type, position);
                        ++count;
                    }
                }
            );
        }
    }
}

class Battle_snapshot
{
public:
    std::vector<std::pair<unit_id_t, int>> attackers; // hit points before
    std::vector<std::pair<unit_id_t, int>> defenders;
    std::vector<std::pair<unit_id_t, int>> main_defender; // one entry
    Battle_record                          record;
};

[[nodiscard]] auto take_battle_snapshot(const Game_state& state, const int player, const Game_command& command, Battle_snapshot& out) -> bool
{
    unit_id_t       unit_id = no_unit_id;
    Tile_coordinate target{};
    if (const Move_command* move = std::get_if<Move_command>(&command)) {
        unit_id = move->unit;
        target  = move->target;
    } else if (const Ranged_attack_command* shot = std::get_if<Ranged_attack_command>(&command)) {
        unit_id = shot->unit;
        target  = shot->target;
        out.record.is_ranged = true;
    } else {
        return false;
    }
    const Unit* unit = state.find_unit(unit_id);
    if ((unit == nullptr) || (unit->player != player)) {
        return false;
    }
    out.attackers.clear();
    out.defenders.clear();
    out.main_defender.clear();
    out.record.attacker_type = unit->type;
    out.record.defender_type = Unit_none;
    out.record.has_city      = false;
    int strongest = -1;
    for (const Unit& other : state.units) {
        if (other.carrier != no_unit_id) {
            continue;
        }
        if ((other.location == target) && (other.player != player)) {
            out.defenders.emplace_back(other.id, std::max(0, other.hit_points)); // a city fights on below 0 (R9)
            const bool is_city_unit = is_city(get_tiles(), other);
            out.record.has_city = out.record.has_city || is_city_unit;
            const int hit_points = get_tiles().get_unit_type(other.type).hit_points;
            if (!is_city_unit && (hit_points > strongest)) {
                strongest                = hit_points;
                out.record.defender_type = other.type;
                out.main_defender.assign(1, out.defenders.back());
            }
        } else if (!out.record.is_ranged && (other.location == unit->location) && (other.player == player)) {
            out.attackers.emplace_back(other.id, std::max(0, other.hit_points));
        }
    }
    if (out.record.is_ranged) {
        out.attackers.emplace_back(unit->id, unit->hit_points);
    }
    if (out.defenders.empty()) {
        return false;
    }
    if (out.record.defender_type == Unit_none) {
        out.record.defender_type = state.find_unit(out.defenders.front().first)->type;
        out.main_defender.assign(1, out.defenders.front());
    }
    return true;
}

[[nodiscard]] auto get_side_loss(const Game_state& state, const std::vector<std::pair<unit_id_t, int>>& side) -> double
{
    int lost = 0;
    int full = 0;
    for (const std::pair<unit_id_t, int>& entry : side) {
        const Unit* unit  = state.find_unit(entry.first);
        const int   after = (unit != nullptr) ? std::max(0, unit->hit_points) : 0;
        lost += entry.second - after;
        full += (unit != nullptr) ? get_tiles().get_unit_type(unit->type).hit_points : entry.second;
    }
    return (full > 0) ? (static_cast<double>(lost) / static_cast<double>(full)) : 0.0;
}

// For POWER_DELUXE_TRACE: what each player has, and the cities without an owner that it knows of
[[nodiscard]] auto describe_trace(const Game_state& state) -> std::string
{
    std::string text = "turn " + std::to_string(state.turn);
    for (int player = 0; player < state.get_player_count(); ++player) {
        std::map<std::string, int> types;
        int                        city_count = 0;
        for (const Unit& unit : state.units) {
            if (unit.player == player) {
                city_count += is_city(get_tiles(), unit) ? 1 : 0;
                if (!is_city(get_tiles(), unit)) {
                    ++types[get_tiles().get_unit_type(unit.type).name];
                }
            }
        }
        int free_count  = 0;
        int known_count = 0;
        state.map.for_each_tile(
            [&state, player, &free_count, &known_count](const Tile_coordinate position) -> void {
                if (is_city_terrain(get_tiles(), state.map, position) && (find_city_unit(get_tiles(), state, position) == nullptr)) {
                    ++free_count;
                    known_count += state.known_terrain[static_cast<std::size_t>(player)].is_known(position) ? 1 : 0;
                }
            }
        );
        text += "\n  player " + std::to_string(player) + ": " + std::to_string(city_count) + " cities, knows " + std::to_string(known_count) + " of " + std::to_string(free_count) + " free ones;";
        for (const std::pair<const std::string, int>& type : types) {
            text += " " + type.first + " " + std::to_string(type.second);
        }
        // Land units by their distance to the nearest unit or city of another player: 1, 2-3, 4-6, 7-12, more
        std::array<int, 5> near_counts{};
        for (const Unit& unit : state.units) {
            if ((unit.player != player) || is_city(get_tiles(), unit) || (get_tiles().get_unit_type(unit.type).battle_type != Battle_type::bit_ground)) {
                continue;
            }
            int nearest = 1000;
            for (const Unit& other : state.units) {
                if ((other.player != player) && (other.player >= 0)) {
                    nearest = std::min(nearest, state.map.distance(unit.location, other.location));
                }
            }
            ++near_counts[(nearest <= 1) ? 0 : (nearest <= 3) ? 1 : (nearest <= 6) ? 2 : (nearest <= 12) ? 3 : 4];
        }
        text += "; from enemies 1/2-3/4-6/7-12/more:";
        for (const int count : near_counts) {
            text += " " + std::to_string(count);
        }
        text += "; makes";
        std::map<std::string, int> products;
        for (const Unit& unit : state.units) {
            if ((unit.player == player) && is_city(get_tiles(), unit)) {
                ++products[(unit.production != Unit_none) ? get_tiles().get_unit_type(unit.production).name : std::string{"nothing"}];
            }
        }
        for (const std::pair<const std::string, int>& product : products) {
            text += " " + product.first + " " + std::to_string(product.second);
        }
    }
    // Each land with a city: its hexes, then for each player its cities and its land units there, then the cities without an owner
    const Islands                   islands{state.map};
    std::map<int, std::vector<int>> lands;
    std::map<int, int>              sizes;
    const std::size_t               columns = (2 * static_cast<std::size_t>(state.get_player_count())) + 1;
    state.map.for_each_tile(
        [&](const Tile_coordinate position) -> void {
            const int land = islands.find(position);
            sizes[land] += 1;
            if (is_city_terrain(get_tiles(), state.map, position) && (find_city_unit(get_tiles(), state, position) == nullptr)) {
                lands[land].resize(columns);
                ++lands[land].back();
            }
        }
    );
    for (const Unit& unit : state.units) {
        const Unit_type& type = get_tiles().get_unit_type(unit.type);
        if ((unit.player < 0) || (unit.carrier != no_unit_id) || (!is_city(get_tiles(), unit) && (type.battle_type != Battle_type::bit_ground))) {
            continue;
        }
        std::vector<int>& counts = lands[islands.find(unit.location)];
        counts.resize(columns);
        ++counts[(2 * static_cast<std::size_t>(unit.player)) + (is_city(get_tiles(), unit) ? 0 : 1)];
    }
    for (const std::pair<const int, std::vector<int>>& land : lands) {
        text += "\n  land " + std::to_string(land.first) + " (" + std::to_string(sizes[land.first]) + " hexes):";
        for (int player = 0; player < state.get_player_count(); ++player) {
            text += " " + std::to_string(land.second[2 * static_cast<std::size_t>(player)]) + "c/" + std::to_string(land.second[(2 * static_cast<std::size_t>(player)) + 1]) + "u";
        }
        text += " free " + std::to_string(land.second.back());
    }
    return text;
}

// Each bot gets make_player_view() of its turn and its commands go to execute(); no network
void play_bots(const Map& map, const Game_parameters& parameters, const int player_count, const uint64_t bot_seed, const int turn_limit, Bot_game& out_game, const std::vector<Bot_settings>& settings = {}, const std::vector<Crowd>& crowds = {})
{
    std::vector<std::string>     names;
    std::vector<Recorded_player> players;
    for (int player = 0; player < player_count; ++player) {
        names.push_back("Bot " + std::to_string(player));
        players.push_back(Recorded_player{.name = names.back(), .kind = Seat_kind::bot});
    }
    out_game = Bot_game{};
    out_game.recording = Game_recording{.header = make_recording_header(get_tiles(), map, parameters, players)};
    Game_state state;
    ASSERT_EQ(create_game(get_tiles(), map, parameters, names, state), Setup_result::ok);
    for (const Crowd& crowd : crowds) {
        add_crowd(crowd, state); // the recording does not have these units
    }
    std::vector<Covered_unit> covered_units;
    std::vector<Bot> bots;
    bots.reserve(static_cast<std::size_t>(player_count));
    for (int player = 0; player < player_count; ++player) {
        const std::size_t seat = static_cast<std::size_t>(player);
        bots.emplace_back(get_tiles(), bot_seed, player, (seat < settings.size()) ? settings[seat] : Bot_settings{});
    }
    std::vector<Game_event> events;
    Player_view             view;
    Command_result          last_result = Command_result::ok;
    std::array<std::set<std::pair<int, Tile_coordinate>>, max_player_count> seen_groups; // by start and target
    std::array<std::set<std::pair<int, Tile_coordinate>>, max_player_count> seen_at_gather;
    out_game.hashes.push_back(get_state_hash(state));
    const char* const trace       = std::getenv("POWER_DELUXE_TRACE"); // the turns between two lines
    int               traced_turn = 0;
    while ((state.winner == no_player) && (state.turn <= turn_limit)) {
        const int player = state.current_player;
        if ((trace != nullptr) && (state.turn >= (traced_turn + std::max(1, std::atoi(trace))))) {
            traced_turn = state.turn;
            GTEST_LOG_(INFO) << describe_trace(state);
        }
        make_player_view(get_tiles(), state, player, events, view);
        if ((out_game.contact_player == no_player) && !view.enemy_units.empty()) {
            out_game.contact_turn   = state.turn;
            out_game.contact_player = player;
        }
        if ((out_game.early_cities[0] == 0) && (state.turn > state.parameters.protection_turn_count)) {
            for (const Unit& unit : state.units) {
                out_game.early_cities[static_cast<std::size_t>(unit.player)] += (is_city(get_tiles(), unit) && (unit.player >= 0)) ? 1 : 0;
            }
        }
        if (((state.turn % 10) == 0) && (out_game.city_history.size() <= static_cast<std::size_t>(state.turn / 10))) {
            std::array<int, max_player_count> cities{};
            for (const Unit& unit : state.units) {
                cities[static_cast<std::size_t>(std::max(0, unit.player))] += (is_city(get_tiles(), unit) && (unit.player >= 0)) ? 1 : 0;
            }
            out_game.city_history.resize(static_cast<std::size_t>(state.turn / 10) + 1, cities);
        }
        if (last_result == Command_result::ok) { // a refused command brings no view
            bots[static_cast<std::size_t>(player)].on_view(view);
        }
        const std::chrono::steady_clock::time_point start   = std::chrono::steady_clock::now();
        const Game_command                          command = bots[static_cast<std::size_t>(player)].next_command(view);
        const double                                decide_time = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        out_game.decide_times[static_cast<std::size_t>(player)]  += decide_time;
        out_game.decide_counts[static_cast<std::size_t>(player)] += 1;
        out_game.longest_decide_times[static_cast<std::size_t>(player)] = std::max(out_game.longest_decide_times[static_cast<std::size_t>(player)], decide_time);
        count_use(state, view, command, out_game.uses[static_cast<std::size_t>(player)]);
        if (std::holds_alternative<End_round_command>(command)) {
            add_covered_units(state, player, covered_units);
            const uint32_t own_bit = 1u << static_cast<uint32_t>(player);
            for (const Siege_group& group : bots[static_cast<std::size_t>(player)].get_sieges()) {
                if (group.phase != Siege_phase::gathering) {
                    continue;
                }
                for (const Siege_member& member : group.members) {
                    const Unit* const unit = state.find_unit(member.unit);
                    if ((unit != nullptr) && ((get_witness_mask(get_tiles(), state, *unit) & ~own_bit) != 0u)) {
                        seen_groups[static_cast<std::size_t>(player)].emplace(group.start_serial, group.target);
                        if (state.map.distance(unit->location, group.gather) <= 2) { // the gathering radius of bot_siege.cpp
                            seen_at_gather[static_cast<std::size_t>(player)].emplace(group.start_serial, group.target);
                        }
                        break;
                    }
                }
            }
        }
        if ((trace != nullptr) && (std::getenv("POWER_DELUXE_TRACE_PLAYER") != nullptr) && (std::atoi(std::getenv("POWER_DELUXE_TRACE_PLAYER")) == player)) {
            const auto name_of = [&state](const unit_id_t id) -> std::string {
                const Unit* const unit = state.find_unit(id);
                return (unit != nullptr) ? (get_tiles().get_unit_type(unit->type).name + "#" + std::to_string(id) + "@" + std::to_string(unit->location.x) + "," + std::to_string(unit->location.y)) : "?";
            };
            if (const Move_command* move = std::get_if<Move_command>(&command)) {
                GTEST_LOG_(INFO) << "t" << state.turn << " move " << name_of(move->unit) << " to " << move->target.x << "," << move->target.y;
            } else if (const Build_command* build = std::get_if<Build_command>(&command)) {
                GTEST_LOG_(INFO) << "t" << state.turn << " build " << name_of(build->unit) << " " << static_cast<int>(build->building);
            } else if (const Set_production_command* production = std::get_if<Set_production_command>(&command)) {
                GTEST_LOG_(INFO) << "t" << state.turn << " produce " << name_of(production->city) << " " << get_tiles().get_unit_type(production->type).name;
            } else if (const Capture_command* capture = std::get_if<Capture_command>(&command)) {
                GTEST_LOG_(INFO) << "t" << state.turn << " capture " << name_of(capture->unit);
            } else if (const Ranged_attack_command* shot = std::get_if<Ranged_attack_command>(&command)) {
                GTEST_LOG_(INFO) << "t" << state.turn << " fire " << name_of(shot->unit) << " at " << shot->target.x << "," << shot->target.y;
            }
        }
        Battle_snapshot      snapshot;
        const bool           is_battle = take_battle_snapshot(state, player, command, snapshot);
        const std::size_t    count   = out_game.recording.commands.size();
        const Command_result result  = execute_and_record(get_tiles(), state, player, Command_issuer::player, command, out_game.recording, events);
        bots[static_cast<std::size_t>(player)].on_result(result);
        last_result = result;
        if (result != Command_result::ok) {
            ++out_game.refused_count;
            ASSERT_LT(out_game.refused_count, 100000) << "the bots keep sending refused commands";
            continue;
        }
        count_survivors(state, covered_units, out_game.uses);
        if (is_battle && (out_game.first_attack_turns[static_cast<std::size_t>(player)] == 0)) {
            out_game.first_attack_turns[static_cast<std::size_t>(player)] = state.turn;
        }
        if (is_battle) {
            ++out_game.attack_counts[static_cast<std::size_t>(player)];
            snapshot.record.attacker_loss = get_side_loss(state, snapshot.attackers);
            snapshot.record.defender_loss = get_side_loss(state, snapshot.defenders);
            snapshot.record.main_loss     = get_side_loss(state, snapshot.main_defender);
            out_game.battles.push_back(snapshot.record);
        }
        for (const Game_event& event : events) {
            if (event.type == Event_type::building_finished) {
                ++out_game.uses[static_cast<std::size_t>(event.player)].built_counts[static_cast<std::size_t>(event.amount)];
            }
            if (event.type == Event_type::terrain_damaged) {
                ++out_game.uses[static_cast<std::size_t>(event.player)].terrain_damage_count;
            }
            if (event.type == Event_type::production_finished) {
                ++out_game.built[static_cast<std::size_t>(event.player)][event.unit_type];
            }
            if (event.type == Event_type::unit_destroyed) {
                out_game.terrain_losses[static_cast<std::size_t>(event.player)] += (event.cause == Event_cause::terrain)     ? 1 : 0;
                out_game.fuel_losses   [static_cast<std::size_t>(event.player)] += (event.cause == Event_cause::out_of_fuel) ? 1 : 0;
                if ((event.cause == Event_cause::combat) || (event.cause == Event_cause::ranged_attack)) {
                    ++out_game.lost[static_cast<std::size_t>(event.player)][event.unit_type];
                }
            }
        }
        ASSERT_EQ(out_game.recording.commands.size(), count + 1);
        if ((out_game.recording.commands.size() % 50) == 0) {
            out_game.hashes.push_back(get_state_hash(state));
        }
    }
    for (std::size_t player = 0; player < bots.size(); ++player) {
        out_game.sieges[player]      = bots[player].get_siege_counts();
        out_game.seen_sieges[player] = static_cast<int>(seen_groups[player].size());
        out_game.seen_at_gather[player] = static_cast<int>(seen_at_gather[player].size());
        out_game.scouts[player]      = bots[player].get_scout_counts();
    }
    for (const Unit& unit : state.units) {
        const bool is_stuck = (get_tiles().get_unit_type(unit.type).fuel > 0) && (unit.fuel == 0);
        out_game.stuck_counts[static_cast<std::size_t>(unit.player)] += is_stuck ? 1 : 0;
    }
    out_game.winner      = state.winner;
    out_game.turn        = state.turn;
    out_game.final_state = state;
}

[[nodiscard]] auto describe_built(const std::map<unit_t, int>& built) -> std::string
{
    std::string text;
    for (const std::pair<const unit_t, int>& entry : built) {
        text += (text.empty() ? "" : ", ") + get_tiles().get_unit_type(entry.first).name + " " + std::to_string(entry.second);
    }
    return text;
}

void expect_winner(const Map& map, const Game_parameters& parameters, const int player_count, const uint64_t seed, const int turn_limit)
{
    Bot_game game;
    play_bots(map, parameters, player_count, seed, turn_limit, game);
    ASSERT_FALSE(testing::Test::HasFatalFailure());
    GTEST_LOG_(INFO) << player_count << " bots, seed " << seed << ": winner " << game.winner << " in turn " << game.turn
                     << ", " << game.recording.commands.size() << " commands, " << game.refused_count << " refused";
    EXPECT_NE(game.winner, no_player) << "seed " << seed << " has no winner in " << turn_limit << " turns";
}

[[nodiscard]] auto make_small_map() -> Map
{
    return make_random_game_map(Start::with_city);
}

[[nodiscard]] auto make_small_parameters(const uint64_t seed, const int player_count) -> Game_parameters
{
    Game_parameters parameters = make_random_game_parameters(seed, Start::with_city);
    parameters.land_city_count   = 3 + player_count;
    parameters.coastal_city_count = 0;
    return parameters;
}

[[nodiscard]] auto read_map(const std::string& path) -> Map
{
    Map              map;
    File_read_stream file{path};
    std::string      error;
    EXPECT_TRUE(map.read(get_tiles(), file, error)) << error;
    return map;
}

}

TEST(Bot, two_bots_play_to_a_winner)
{
    for (const uint64_t seed : {1, 2, 3, 4}) {
        expect_winner(make_small_map(), make_small_parameters(seed, 2), 2, seed, small_turn_limit);
    }
}

TEST(Bot, four_bots_play_to_a_winner)
{
    for (const uint64_t seed : {1, 2, 3}) {
        expect_winner(make_small_map(), make_small_parameters(seed, 4), 4, seed, small_turn_limit);
    }
}

// The shipped map is three large islands, so a game takes long: here it must go on without refusals
TEST(Bot, two_bots_play_the_shipped_map_without_refused_commands)
{
    Game_parameters parameters;
    parameters.seed = 7;
    Bot_game        game;
    play_bots(read_map(std::string{POWER_DELUXE_TEST_RESOURCE_DIR} + "/map_new"), parameters, 2, 7, shipped_turn_limit, game);
    ASSERT_FALSE(HasFatalFailure());
    GTEST_LOG_(INFO) << "shipped map: " << game.recording.commands.size() << " commands, " << game.refused_count << " refused, turn " << game.turn;
    for (std::size_t player = 0; player < 2; ++player) {
        GTEST_LOG_(INFO) << "player " << player << ": " << (game.decide_times[player] / game.decide_counts[player]) << " ms per command, built "
                         << describe_built(game.built[player]);
    }
    EXPECT_EQ(game.refused_count, 0);
    EXPECT_GT(game.turn, shipped_turn_limit);
    Replay replay{get_tiles(), game.recording, Replay_settings{.keyframe_interval = 64}};
    EXPECT_EQ(replay.go_to(game.recording.commands.size()), game.recording.commands.size()) << replay.get_error();
    EXPECT_TRUE(replay.get_state() == game.final_state);
}

TEST(Bot, the_same_seeds_give_the_same_recording)
{
    for (const int player_count : {2, 4}) {
        Bot_game first;
        Bot_game second;
        Bot_game other;
        const Map             map        = make_small_map();
        const Game_parameters parameters = make_small_parameters(5, player_count);
        play_bots(map, parameters, player_count, 5, small_turn_limit, first);
        play_bots(map, parameters, player_count, 5, small_turn_limit, second);
        ASSERT_FALSE(HasFatalFailure());
        EXPECT_FALSE(first.recording.commands.empty());
        EXPECT_TRUE(first.recording == second.recording);
        EXPECT_TRUE(first.final_state == second.final_state);

        play_bots(map, parameters, player_count, 6, small_turn_limit, other); // other bot seed, same game
        EXPECT_FALSE(first.recording == other.recording);
    }
}

TEST(Bot, the_recording_is_scrubbed_to_every_position_it_was_hashed_at)
{
    const Map             map        = make_small_map();
    const Game_parameters parameters = make_small_parameters(8, 3);
    Bot_game              game;
    play_bots(map, parameters, 3, 8, small_turn_limit, game);
    ASSERT_FALSE(HasFatalFailure());
    ASSERT_GT(game.hashes.size(), 3u);

    Replay replay{get_tiles(), game.recording, Replay_settings{.keyframe_interval = 16}};
    ASSERT_TRUE(replay.get_error().empty()) << replay.get_error();
    // Forward, backward and by jumps
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < game.hashes.size(); ++i) {
        order.push_back(i);
    }
    Random random{99};
    for (std::size_t i = order.size(); i > 1; --i) {
        std::swap(order[i - 1], order[static_cast<std::size_t>(random.uniform(static_cast<int>(i)))]);
    }
    for (const std::size_t i : order) {
        const std::size_t position = i * 50;
        ASSERT_EQ(replay.go_to(position), position) << replay.get_error();
        EXPECT_EQ(get_state_hash(replay.get_state()), game.hashes[i]) << "position " << position;
    }
    ASSERT_EQ(replay.go_to(game.recording.commands.size()), game.recording.commands.size());
    EXPECT_TRUE(replay.get_state() == game.final_state);
}

TEST(Bot, a_refused_command_makes_its_unit_done_for_the_round)
{
    Game_state state = make_random_game_state(3, 2, Start::with_city);
    Bot        bot{get_tiles(), 3, 0};
    Player_view view;
    std::vector<Game_event> events;
    make_player_view(get_tiles(), state, 0, events, view);
    bot.on_view(view);

    std::map<unit_id_t, int> unit_counts;
    int                      call_count = 0;
    for (; call_count < 1000; ++call_count) {
        const Game_command command = bot.next_command(view);
        if (std::holds_alternative<End_round_command>(command)) {
            break;
        }
        if (const Move_command* move = std::get_if<Move_command>(&command)) {
            ++unit_counts[move->unit];
        } else if (const Set_production_command* production = std::get_if<Set_production_command>(&command)) {
            ++unit_counts[production->city];
        } else if (const Capture_command* capture = std::get_if<Capture_command>(&command)) {
            ++unit_counts[capture->unit];
        }
        bot.on_result(Command_result::not_enough_move_points); // whatever the host says, the command does not happen
    }
    EXPECT_LT(call_count, 1000);
    EXPECT_GT(call_count, 0);
    for (const std::pair<const unit_id_t, int>& entry : unit_counts) {
        EXPECT_EQ(entry.second, 1) << "unit " << entry.first;
    }
}

// A larger continent with woods, hills and swamp, the same from each seed
[[nodiscard]] auto make_continent_map() -> Map
{
    Map    map = make_map(36, 30, Terrain_default);
    Random random{2026};
    for (const terrain_t terrain : {41u, 45u, 52u, 8u, 6u}) { // forest, mountain, rough, swamp, coast
        for (int patch = 0; patch < 9; ++patch) {
            const Tile_coordinate center{static_cast<coordinate_t>(random.uniform(36)), static_cast<coordinate_t>(random.uniform(30))};
            map.hex_circle(
                center, 0, 1 + random.uniform(2),
                [&map, terrain](const Tile_coordinate position) -> void {
                    map.set_terrain_tile(position, get_tiles().get_terrain_tile_from_terrain(static_cast<terrain_t>(terrain)));
                }
            );
        }
    }
    return map;
}

[[nodiscard]] auto make_continent_parameters(const uint64_t seed) -> Game_parameters
{
    Game_parameters parameters;
    parameters.seed                  = seed;
    parameters.coastal_city_count    = 0;
    parameters.land_city_count       = 14;
    parameters.minimum_city_distance = 5;
    parameters.starting_city_count   = 3;
    return parameters;
}

// Land around a sea with ports on both shores, so that ships meet and the game can be won on land
[[nodiscard]] auto make_sea_map() -> Map
{
    constexpr terrain_t coast      = 6;
    constexpr terrain_t deep_water = 1;
    Map map = make_map(36, 30, Terrain_default);
    map.for_each_tile(
        [&map](const Tile_coordinate position) -> void {
            if ((position.y >= 9) && (position.y <= 21)) {
                const bool is_coast = (position.y <= 10) || (position.y >= 20);
                map.set_terrain_tile(position, get_tiles().get_terrain_tile_from_terrain(is_coast ? coast : deep_water));
            }
        }
    );
    return map;
}

// Two rivers that only bridges cross
[[nodiscard]] auto make_river_map(const terrain_t river, const terrain_t crossing) -> Map
{
    Map map = make_map(36, 30, Terrain_default);
    map.for_each_tile(
        [&map, river, crossing](const Tile_coordinate position) -> void {
            if ((position.x % 18) == 9) {
                const bool is_bridge = (position.y % 10) == 5;
                map.set_terrain_tile(position, get_tiles().get_terrain_tile_from_terrain(is_bridge ? crossing : river));
            }
        }
    );
    return map;
}

enum class Map_kind : unsigned int {
    small_map = 0,
    continent,
    sea,
    river,
    strait, // the same with shallow water and no bridges: only units on foot cross it
    crowd, // the continent, with nearly as many units as a player can have
    fleet, // the sea, with submarines and large ships from the start
    file,  // POWER_DELUXE_MAP names the file of a map, played with the parameters of a new game
    generated // a map of its own for each POWER_DELUXE_GAMES_PER_MAP seeds (generated_map.hpp)
};

[[nodiscard]] auto c_str(const Map_kind kind) -> const char*
{
    switch (kind) {
        case Map_kind::small_map: return "Small map";
        case Map_kind::continent: return "Continent";
        case Map_kind::sea:       return "Sea";
        case Map_kind::river:     return "River";
        case Map_kind::strait:    return "Strait";
        case Map_kind::crowd:     return "Crowd";
        case Map_kind::fleet:     return "Fleet";
        case Map_kind::file:      return "File";
        case Map_kind::generated: return "Generated";
    }
    return "?";
}

// Seeds 1 to N play the first generated map, N + 1 to 2N the second and so on; N is POWER_DELUXE_GAMES_PER_MAP, 8 without it
[[nodiscard]] auto get_map_seed(const uint64_t seed) -> uint64_t
{
    const char* const text  = std::getenv("POWER_DELUXE_GAMES_PER_MAP");
    const int         count = (text != nullptr) ? std::max(1, std::atoi(text)) : 8;
    return (std::max<uint64_t>(seed, 1) - 1) / static_cast<uint64_t>(count);
}

[[nodiscard]] auto make_comparison_map(const Map_kind kind, const uint64_t seed) -> Map
{
    switch (kind) {
        case Map_kind::generated: return make_generated_map(get_map_seed(seed));
        case Map_kind::small_map: return make_small_map();
        case Map_kind::sea:       return make_sea_map();
        case Map_kind::fleet:     return make_sea_map();
        case Map_kind::river:     return make_river_map(5, Terrain_bridges[direction_north_east]);
        case Map_kind::strait:    return make_river_map(6, 6);
        case Map_kind::file:      return read_map(std::getenv("POWER_DELUXE_MAP"));
        default:                  return make_continent_map();
    }
}

[[nodiscard]] auto make_comparison_parameters(const Map_kind kind, const uint64_t seed, const Map& map) -> Game_parameters
{
    if (kind == Map_kind::generated) {
        return make_generated_parameters(seed, map);
    }
    if (kind == Map_kind::file) {
        return Game_parameters{.seed = seed}; // the island map has coastal cities then, to build ships in
    }
    if (kind == Map_kind::small_map) {
        return make_small_parameters(seed, 2);
    }
    Game_parameters parameters = make_continent_parameters(seed);
    if ((kind == Map_kind::crowd) || (kind == Map_kind::fleet)) {
        parameters.starting_technology = 50;
    }
    if (kind == Map_kind::crowd) {
        parameters.max_turn_count = 60; // then the cities decide, so that no game goes on for long with so many units
    }
    if ((kind == Map_kind::sea) || (kind == Map_kind::fleet)) {
        parameters.coastal_city_count = 12;
        parameters.land_city_count    = 2;
    }
    return parameters;
}

[[nodiscard]] auto make_comparison_crowds(const Map_kind kind) -> std::vector<Crowd>
{
    constexpr unit_t cruiser    = 18;
    constexpr unit_t carrier    = 19;
    constexpr unit_t battleship = 20;
    constexpr unit_t submarine  = 22;
    switch (kind) {
        case Map_kind::crowd: return {Crowd{.type = infantry_unit_type, .count = 230}};
        case Map_kind::fleet: return {Crowd{.type = submarine, .count = 8}, Crowd{.type = battleship, .count = 2}, Crowd{.type = cruiser, .count = 2}, Crowd{.type = carrier, .count = 2}};
        default:              return {};
    }
}

// The cities and units that each player has left, and those of them that are hidden
[[nodiscard]] auto describe_players(const Game_state& state) -> std::string
{
    std::vector<Player_count> counts;
    count_players(get_tiles(), state, counts);
    std::string text;
    for (int player = 0; player < state.get_player_count(); ++player) {
        const Player_count&  count     = counts[static_cast<std::size_t>(player)];
        const std::ptrdiff_t low_count = std::count_if(
            state.units.begin(), state.units.end(), [player](const Unit& unit) -> bool { return (unit.player == player) && (unit.mode == Unit_mode::low); }
        );
        text += "; player " + std::to_string(player) + " has " + std::to_string(count.cities) + " cities, " + std::to_string(count.units) + " units, " + std::to_string(low_count) + " hidden";
    }
    return text;
}

class Comparison_result
{
public:
    std::array<int, 2>                   wins{};  // of the new bot, by its seat
    std::array<int, 2>                   games{};
    int                                  stalemate_count{0};
    int                                  refused_count{0};
    std::array<double, 2>                times{}; // old, new
    std::array<int, 2>                   counts{};
    std::array<std::map<unit_t, int>, 2> built;
    std::array<int, 2>                   terrain_losses{}; // old, new
    std::array<int, 2>                   fuel_losses   {};
    std::array<int, 2>                   stuck_counts  {};
    std::array<Feature_uses, 2>          uses;
    std::array<Siege_counts, 2>          sieges{};
    std::array<int, 2>                   seen_sieges{};
    std::array<int, 2>                   seen_at_gather{};
    std::array<Scout_counts, 2>          scouts{};
};

void compare(const Map_kind kind, const Bot_settings& opponent, const int seed_count, Comparison_result& out, const Bot_settings& challenger = Bot_settings{}, const int first_seed = 1)
{
    constexpr int turn_limit = 200;
    const std::vector<Crowd> crowds = make_comparison_crowds(kind);
    for (int seed = first_seed; seed < (first_seed + seed_count); ++seed) {
        for (int new_seat = 0; new_seat < 2; ++new_seat) {
            std::vector<Bot_settings> settings(2, opponent);
            settings[static_cast<std::size_t>(new_seat)] = challenger;
            const uint64_t        game_seed  = static_cast<uint64_t>(seed);
            const Map             map        = make_comparison_map(kind, game_seed);
            const Game_parameters parameters = make_comparison_parameters(kind, game_seed, map);
            Bot_game              game;
            play_bots(map, parameters, 2, game_seed, turn_limit, game, settings, crowds);
            ASSERT_FALSE(testing::Test::HasFatalFailure());
            ++out.games[static_cast<std::size_t>(new_seat)];
            out.wins[static_cast<std::size_t>(new_seat)] += (game.winner == new_seat) ? 1 : 0;
            out.stalemate_count                          += (game.winner == no_player) ? 1 : 0;
            out.refused_count                            += game.refused_count;
            for (std::size_t seat = 0; seat < 2; ++seat) {
                const std::size_t side = (static_cast<int>(seat) == new_seat) ? 1 : 0;
                out.times [side] += game.decide_times [seat];
                out.counts[side] += game.decide_counts[seat];
                out.terrain_losses[side] += game.terrain_losses[seat];
                out.fuel_losses   [side] += game.fuel_losses   [seat];
                out.stuck_counts  [side] += game.stuck_counts  [seat];
                out.uses          [side].add(game.uses[seat]);
                out.sieges[side].started  += game.sieges[seat].started;
                out.sieges[side].ringed   += game.sieges[seat].ringed;
                out.sieges[side].taken    += game.sieges[seat].taken;
                out.sieges[side].given_up += game.sieges[seat].given_up;
                out.sieges[side].dropped  += game.sieges[seat].dropped;
                out.seen_sieges[side]     += game.seen_sieges[seat];
                out.seen_at_gather[side]  += game.seen_at_gather[seat];
                out.scouts[side].recruited += game.scouts[seat].recruited;
                out.scouts[side].lost      += game.scouts[seat].lost;
                for (const std::pair<const unit_t, int>& entry : game.built[seat]) {
                    out.built[side][entry.first] += entry.second;
                }
            }
            GTEST_LOG_(INFO) << "seed " << seed << ", new bot in seat " << new_seat << ": winner " << game.winner << " in turn " << game.turn << describe_players(game.final_state);
        }
    }
}

[[nodiscard]] auto describe_uses(const Feature_uses& uses) -> std::string
{
    const auto describe_survivors = [&uses](const Unit_mode mode) -> std::string {
        const std::size_t index = static_cast<std::size_t>(mode);
        return std::to_string(uses.survivor_counts[index]) + " of " + std::to_string(uses.covered_counts[index]);
    };
    std::string buildings;
    for (const Building_info& info : get_buildings()) {
        const std::size_t index = static_cast<std::size_t>(info.building);
        buildings += std::string{"; "} + info.name + " begun " + std::to_string(uses.begun_counts[index]) + " built " + std::to_string(uses.built_counts[index]);
    }
    return "hid " + std::to_string(uses.hide_count) + ", came up " + std::to_string(uses.rise_count) + ", attacked hidden " + std::to_string(uses.low_attack_count) +
        " (" + std::to_string(uses.blind_shot_count) + " without sight), disbanded " + std::to_string(uses.disband_count) + ", fired at terrain " + std::to_string(uses.terrain_shot_count) +
        " and damaged it " + std::to_string(uses.terrain_damage_count) + ", changed products " + std::to_string(uses.product_change_count) + " losing progress " +
        std::to_string(uses.lost_progress) + ", aircraft boarded ships " + std::to_string(uses.boarding_count) + " and took off from them " + std::to_string(uses.take_off_count) + "; near an enemy lived on " + describe_survivors(Unit_mode::low) + " hidden and " + describe_survivors(Unit_mode::normal) + " others" + buildings;
}

void log_comparison(const std::string& name, const Comparison_result& result)
{
    GTEST_LOG_(INFO) << name << ": the new bot wins " << result.wins[0] << " of " << result.games[0] << " in seat 0 and " << result.wins[1] << " of "
                     << result.games[1] << " in seat 1, " << result.stalemate_count << " without a winner, " << result.refused_count << " refused";
    for (std::size_t side = 0; side < 2; ++side) {
        const std::string bot = name + ", " + ((side == 0) ? "old" : "new") + " bot: ";
        GTEST_LOG_(INFO) << bot << (result.times[side] / result.counts[side]) << " ms per command, lost " << result.terrain_losses[side] << " to terrain and "
                         << result.fuel_losses[side] << " to empty tanks, " << result.stuck_counts[side] << " ships stuck at the end, built " << describe_built(result.built[side]);
        GTEST_LOG_(INFO) << bot << describe_uses(result.uses[side]);
        const Siege_counts& sieges = result.sieges[side];
        GTEST_LOG_(INFO) << bot << "sieges started " << sieges.started << ", ringed " << sieges.ringed << ", taken " << sieges.taken << ", given up " << sieges.given_up
                         << ", dropped " << sieges.dropped << ", seen while gathering " << result.seen_sieges[side] << " (at the gathering place " << result.seen_at_gather[side] << "); scouts " << result.scouts[side].recruited
                         << ", lost " << result.scouts[side].lost;
    }
}

// For runs side by side: POWER_DELUXE_FIRST_SEED and POWER_DELUXE_SEED_COUNT
[[nodiscard]] auto get_number(const char* const name, const int fallback) -> int
{
    const char* const text = std::getenv(name);
    return (text != nullptr) ? std::atoi(text) : fallback;
}

TEST(Bot_comparison, the_new_bot_beats_the_old_one_in_a_few_games)
{
    Comparison_result result;
    compare(Map_kind::small_map, make_nearest_attack_settings(), 4, result);
    ASSERT_FALSE(HasFatalFailure());
    log_comparison("Small map", result);
    EXPECT_GE(result.wins[0] + result.wins[1], 6);
}

// Long: run it by name with --gtest_also_run_disabled_tests
TEST(Bot_comparison, DISABLED_the_new_bot_beats_the_old_one)
{
    Comparison_result small_result;
    Comparison_result continent;
    compare(Map_kind::small_map, make_nearest_attack_settings(), 20, small_result);
    compare(Map_kind::continent, make_nearest_attack_settings(), 20, continent);
    ASSERT_FALSE(HasFatalFailure());
    log_comparison("Small map", small_result);
    log_comparison("Continent", continent);
    EXPECT_GT(small_result.wins[0] + small_result.wins[1], 26);
    EXPECT_GT(continent.wins[0] + continent.wins[1], 26);
}

// The old bot with one half of the new one
TEST(Bot_comparison, DISABLED_each_part_against_the_old_one)
{
    Bot_settings production_only = make_nearest_attack_settings();
    production_only.production = Production_policy::counters;
    Bot_settings attack_only = make_nearest_attack_settings();
    attack_only.attack = Attack_policy::oracle;
    for (const Bot_settings& settings : {attack_only, production_only}) {
        Comparison_result result;
        compare(Map_kind::continent, make_nearest_attack_settings(), 10, result, settings);
        ASSERT_FALSE(HasFatalFailure());
        log_comparison((settings.attack == Attack_policy::oracle) ? "Attacks only" : "Production only", result);
    }
}

// The new bot is the one that fires
TEST(Bot_comparison, DISABLED_firing_against_not_firing)
{
    const Bot_settings without_fire{.fire = Fire_policy::never};
    Comparison_result  small_result;
    Comparison_result  continent;
    compare(Map_kind::small_map, without_fire, 20, small_result);
    compare(Map_kind::continent, without_fire, 20, continent);
    ASSERT_FALSE(HasFatalFailure());
    log_comparison("Small map", small_result);
    log_comparison("Continent", continent);
    EXPECT_GT(small_result.wins[0] + small_result.wins[1] + continent.wins[0] + continent.wins[1], 40);
}

// The new bot is the one that looks at ways; the seeds are no others' so that nothing is fitted to them
TEST(Bot_comparison, DISABLED_ways_against_distances)
{
    constexpr int     first_seed = 1001;
    Comparison_result small_result;
    Comparison_result continent;
    compare(Map_kind::small_map, make_distance_settings(), 20, small_result, make_plain_settings(), first_seed);
    compare(Map_kind::continent, make_distance_settings(), 20, continent, make_plain_settings(), first_seed);
    ASSERT_FALSE(HasFatalFailure());
    log_comparison("Small map", small_result);
    log_comparison("Continent", continent);
    EXPECT_GT(small_result.wins[0] + small_result.wins[1] + continent.wins[0] + continent.wins[1], 40);
}

// Each of the settings of the ways alone
TEST(Bot_comparison, DISABLED_each_part_of_the_ways)
{
    Bot_settings path_mode_only = make_distance_settings();
    path_mode_only.path_mode = Path_mode::avoid_terrain_damage;
    Bot_settings target_only = make_distance_settings();
    target_only.target = Target_policy::by_way;
    Bot_settings home_only = make_distance_settings();
    home_only.home = Home_policy::by_way;
    const std::vector<std::pair<std::string, Bot_settings>> parts{{"Path mode", path_mode_only}, {"Target", target_only}, {"Home", home_only}, {"All", make_plain_settings()}};
    for (const std::pair<std::string, Bot_settings>& part : parts) {
        Comparison_result small_result;
        Comparison_result continent;
        compare(Map_kind::small_map, make_distance_settings(), 20, small_result, part.second);
        compare(Map_kind::continent, make_distance_settings(), 20, continent, part.second);
        ASSERT_FALSE(HasFatalFailure());
        log_comparison(part.first + ", small map", small_result);
        log_comparison(part.first + ", continent", continent);
    }
}

// Hiding, disbanding and shelling, each alone and all of them, against the bot without them
class Bot_feature_comparison : public testing::TestWithParam<Map_kind>
{
protected:
    void compare_with_plain(const std::string& name, const Bot_settings& settings)
    {
        compare_with(name, make_plain_settings(), settings);
    }

    void compare_with(const std::string& name, const Bot_settings& opponent, const Bot_settings& settings)
    {
        Comparison_result result;
        compare(GetParam(), opponent, get_number("POWER_DELUXE_SEED_COUNT", 20), result, settings, get_number("POWER_DELUXE_FIRST_SEED", 2001));
        ASSERT_FALSE(HasFatalFailure());
        log_comparison(name + ", " + c_str(GetParam()), result);
        EXPECT_EQ(result.refused_count, 0);
    }
};

TEST_P(Bot_feature_comparison, DISABLED_all)
{
    compare_with_plain("All", make_settings_without_building());
}

// What chance and the maps give: the games without a winner
TEST_P(Bot_feature_comparison, DISABLED_none)
{
    compare_with_plain("None", make_plain_settings());
}

TEST_P(Bot_feature_comparison, DISABLED_stealth)
{
    Bot_settings settings = make_plain_settings();
    settings.stealth = Stealth_policy::when_it_pays;
    compare_with_plain("Stealth", settings);
}

TEST_P(Bot_feature_comparison, DISABLED_disband)
{
    Bot_settings settings = make_plain_settings();
    settings.disband = Disband_policy::at_unit_limit;
    compare_with_plain("Disband", settings);
}

TEST_P(Bot_feature_comparison, DISABLED_shelling)
{
    Bot_settings settings = make_plain_settings();
    settings.shelling = Shelling_policy::bridges;
    compare_with_plain("Shelling", settings);
}

// Building, each kind alone and all of them, against the bot that builds nothing but units
TEST_P(Bot_feature_comparison, DISABLED_building)
{
    compare_with("Building", make_settings_without_building(), Bot_settings{});
}

TEST_P(Bot_feature_comparison, DISABLED_no_building)
{
    compare_with("No building", make_settings_without_building(), make_settings_without_building());
}

TEST_P(Bot_feature_comparison, DISABLED_digging)
{
    Bot_settings settings = make_settings_without_building();
    settings.digging = Digging_policy::when_waiting;
    compare_with("Digging", make_settings_without_building(), settings);
}

TEST_P(Bot_feature_comparison, DISABLED_roads)
{
    Bot_settings settings = make_settings_without_building();
    settings.roads = Road_policy::on_ways_of_many;
    compare_with("Roads", make_settings_without_building(), settings);
}

TEST_P(Bot_feature_comparison, DISABLED_bridges)
{
    Bot_settings settings = make_settings_without_building();
    settings.bridges = Bridge_policy::for_heavy_units;
    compare_with("Bridges", make_settings_without_building(), settings);
}

// A city keeps its product unless another one is clearly better, against changing for any better score
TEST_P(Bot_feature_comparison, DISABLED_product_keeping)
{
    Bot_settings changing;
    changing.product_change = Product_change_policy::any_better;
    compare_with("Product keeping", changing, Bot_settings{});
}

// Warships next to transports and air bases, against ships that go alone
TEST_P(Bot_feature_comparison, DISABLED_escorts)
{
    Bot_settings escorts;
    escorts.escorts = Escort_policy::warships;
    compare_with("Escorts", Bot_settings{}, escorts);
}

// Carriers as air bases, against the bot whose aircraft fly from cities only
TEST_P(Bot_feature_comparison, DISABLED_carriers)
{
    Bot_settings air_base;
    air_base.carriers = Carrier_policy::air_base;
    compare_with("Carriers", Bot_settings{}, air_base);
}

// The cities plan production together, against each city for itself
TEST_P(Bot_feature_comparison, DISABLED_production_plan)
{
    Bot_settings per_city;
    per_city.production_plan = Production_plan::per_city;
    compare_with("Production plan", per_city, Bot_settings{});
}

// The demands of the plans of the bot first, against each city for itself
TEST_P(Bot_feature_comparison, DISABLED_production_by_plan)
{
    compare_with("Production by plan", make_settings_without_production_plan(), Bot_settings{});
}

// Siege groups, against the bot without them
TEST_P(Bot_feature_comparison, DISABLED_siege)
{
    compare_with("Siege", make_settings_without_siege(), Bot_settings{});
}

// Siege guns out of reach of the garrison, against the nearest firing hex
TEST_P(Bot_feature_comparison, DISABLED_gun_position)
{
    compare_with("Gun position", Bot_settings{.gun_position = Gun_position_policy::nearest}, Bot_settings{});
}

// Scouts, against the bot without them
TEST_P(Bot_feature_comparison, DISABLED_scouts)
{
    compare_with("Scouts", make_settings_without_scouts(), Bot_settings{});
}

// Siege groups that gather out of sight and go in together, against groups that gather near the city
TEST_P(Bot_feature_comparison, DISABLED_staging)
{
    compare_with("Staging", make_settings_without_staging(), Bot_settings{});
}

// Siege guns that take no cities, wait out of reach and idle in own cities, against guns used like capturers
TEST_P(Bot_feature_comparison, DISABLED_gun_use)
{
    compare_with("Gun use", Bot_settings{.gun_use = Gun_use_policy::like_capturers}, Bot_settings{});
}

// Crossing water, where there is nothing to cross for
TEST_P(Bot_feature_comparison, DISABLED_crossing)
{
    Comparison_result result;
    compare(GetParam(), make_settings_without_crossing(), get_number("POWER_DELUXE_SEED_COUNT", 20), result, Bot_settings{}, get_number("POWER_DELUXE_FIRST_SEED", 2001));
    ASSERT_FALSE(HasFatalFailure());
    log_comparison(std::string{"Crossing, "} + c_str(GetParam()), result);
    EXPECT_EQ(result.refused_count, 0);
}

INSTANTIATE_TEST_SUITE_P(
    Maps,
    Bot_feature_comparison,
    testing::Values(Map_kind::small_map, Map_kind::continent, Map_kind::sea, Map_kind::river, Map_kind::strait, Map_kind::crowd, Map_kind::fleet, Map_kind::file, Map_kind::generated),
    [](const testing::TestParamInfo<Map_kind>& info) -> std::string {
        std::string name = c_str(info.param);
        std::replace(name.begin(), name.end(), ' ', '_');
        return name;
    }
);

TEST(Bot_comparison, DISABLED_games_of_the_bot_of_distances_against_itself)
{
    Comparison_result small_result;
    Comparison_result continent;
    compare(Map_kind::small_map, make_distance_settings(), 10, small_result, make_distance_settings());
    compare(Map_kind::continent, make_distance_settings(), 10, continent, make_distance_settings());
    ASSERT_FALSE(HasFatalFailure());
    log_comparison("Small map", small_result);
    log_comparison("Continent", continent);
}

TEST(Bot_comparison, DISABLED_games_of_the_new_bot_against_itself)
{
    Comparison_result small_result;
    Comparison_result continent;
    compare(Map_kind::small_map, Bot_settings{}, 10, small_result);
    compare(Map_kind::continent, Bot_settings{}, 10, continent);
    ASSERT_FALSE(HasFatalFailure());
    log_comparison("Small map", small_result);
    log_comparison("Continent", continent);
}

TEST(Bot_comparison, DISABLED_games_of_the_old_bot_against_itself)
{
    for (const uint64_t seed : {1, 2, 3, 4}) {
        Bot_game game;
        play_bots(make_small_map(), make_small_parameters(seed, 2), 2, seed, small_turn_limit, game, {make_nearest_attack_settings(), make_nearest_attack_settings()});
        GTEST_LOG_(INFO) << "seed " << seed << ": winner " << game.winner << " in turn " << game.turn << ", " << game.recording.commands.size() << " commands";
    }
}

// POWER_DELUXE_BOT_SETTINGS: without_scouts, without_staging or without_b5; the bot with everything without it
[[nodiscard]] auto get_series_settings() -> Bot_settings
{
    const char* const name = std::getenv("POWER_DELUXE_BOT_SETTINGS");
    const std::string text = (name != nullptr) ? std::string{name} : std::string{};
    if (text == "without_scouts") {
        return make_settings_without_scouts();
    }
    if (text == "without_staging") {
        return make_settings_without_staging();
    }
    if (text == "without_b5") {
        Bot_settings settings = make_settings_without_scouts();
        settings.staging      = Staging_policy::near_city;
        return settings;
    }
    EXPECT_TRUE(text.empty()) << "POWER_DELUXE_BOT_SETTINGS " << text;
    return Bot_settings{};
}

// The balance of the unit types (doc/plans/power_deluxe_balance.md B3): the bot against itself, one JSON line per game.
// POWER_DELUXE_BALANCE_OUTPUT names the file, POWER_DELUXE_FIRST_SEED and POWER_DELUXE_SEED_COUNT the games, POWER_DELUXE_TEST_UNIT_TYPES the definitions.
class Balance_series : public testing::TestWithParam<Map_kind>
{
};

TEST_P(Balance_series, DISABLED_bot_against_itself)
{
    const char* const output_path = std::getenv("POWER_DELUXE_BALANCE_OUTPUT");
    ASSERT_NE(output_path, nullptr) << "POWER_DELUXE_BALANCE_OUTPUT names the file of the results";
    std::ofstream output{output_path, std::ios::app};
    ASSERT_TRUE(output.good()) << output_path;
    const char* const        unit_types = std::getenv("POWER_DELUXE_TEST_UNIT_TYPES");
    const Map_kind           kind       = GetParam();
    const std::vector<Crowd> crowds     = make_comparison_crowds(kind);
    const int                first_seed = get_number("POWER_DELUXE_FIRST_SEED", 1);
    const int                seed_count = get_number("POWER_DELUXE_SEED_COUNT", 10);
    const Bot_settings       settings   = get_series_settings();
    const auto name_of = [](const unit_t type) -> std::string { return get_tiles().get_unit_type(type).name; };
    for (int seed = first_seed; seed < (first_seed + seed_count); ++seed) {
        const uint64_t game_seed = static_cast<uint64_t>(seed);
        Bot_game              game;
        const Map             map        = make_comparison_map(kind, game_seed);
        const Game_parameters parameters = make_comparison_parameters(kind, game_seed, map);
        play_bots(map, parameters, 2, game_seed, 2000, game, std::vector<Bot_settings>(2, settings), crowds);
        ASSERT_FALSE(HasFatalFailure());
        nlohmann::json line{
            {"definitions", (unit_types != nullptr) ? unit_types : "tests"}, {"map", c_str(kind)}, {"seed", seed},
            {"winner", game.winner}, {"turn", game.turn}, {"refused", game.refused_count},
            {"contact", {game.contact_turn, game.contact_player}}, {"early_cities", {game.early_cities[0], game.early_cities[1]}}
        };
        for (std::size_t player = 0; player < 2; ++player) {
            nlohmann::json built = nlohmann::json::object();
            nlohmann::json lost  = nlohmann::json::object();
            for (const std::pair<const unit_t, int>& entry : game.built[player]) { built[name_of(entry.first)] = entry.second; }
            for (const std::pair<const unit_t, int>& entry : game.lost[player])  { lost [name_of(entry.first)] = entry.second; }
            line["built"].push_back(built);
            line["lost"].push_back(lost);
            const Siege_counts& sieges = game.sieges[player];
            line["sieges"].push_back(nlohmann::json::array({sieges.started, sieges.ringed, sieges.taken, sieges.given_up, sieges.dropped, game.seen_sieges[player], game.seen_at_gather[player]}));
            line["scouts"].push_back(nlohmann::json::array({game.scouts[player].recruited, game.scouts[player].lost}));
        }
        nlohmann::json battles = nlohmann::json::array();
        for (const Battle_record& battle : game.battles) {
            battles.push_back(nlohmann::json::array({name_of(battle.attacker_type), name_of(battle.defender_type), battle.is_ranged ? 1 : 0, battle.has_city ? 1 : 0,
                std::round(battle.attacker_loss * 1000.0) / 1000.0, std::round(battle.defender_loss * 1000.0) / 1000.0, std::round(battle.main_loss * 1000.0) / 1000.0}));
        }
        line["battles"] = battles;
        output << line.dump() << "\n";
        output.flush();
        GTEST_LOG_(INFO) << c_str(kind) << " seed " << seed << ": winner " << game.winner << " in turn " << game.turn << ", " << game.battles.size() << " battles";
    }
}

INSTANTIATE_TEST_SUITE_P(
    Maps,
    Balance_series,
    testing::Values(Map_kind::small_map, Map_kind::continent, Map_kind::sea, Map_kind::river, Map_kind::file, Map_kind::generated),
    [](const testing::TestParamInfo<Map_kind>& info) -> std::string {
        std::string name = c_str(info.param);
        std::replace(name.begin(), name.end(), ' ', '_');
        return name;
    }
);

// A bot by name, for the series: "default", a make_settings_without_*() as "without_scouts" and so on, then ";key=value" for single
// values of Bot_settings, as in "default;city_worth=60;siege_groups=2"
[[nodiscard]] auto find_named_settings(const std::string& text) -> Bot_settings
{
    const std::size_t name_end = text.find(';');
    const std::string name     = text.substr(0, name_end);
    Bot_settings      settings;
    if (name == "without_scouts") {
        settings = make_settings_without_scouts();
    } else if (name == "without_claims") {
        settings = make_settings_without_claims();
    } else if (name == "without_staging") {
        settings = make_settings_without_staging();
    } else if (name == "without_siege") {
        settings = make_settings_without_siege();
    } else if (name == "without_crossing") {
        settings = make_settings_without_crossing();
    } else if (name == "without_production_plan") {
        settings = make_settings_without_production_plan();
    } else if (name == "without_building") {
        settings = make_settings_without_building();
    } else if (name == "plain") {
        settings = make_plain_settings();
    } else if (parse_bot_style(name).has_value()) {
        settings = make_style_settings(parse_bot_style(name).value());
    } else {
        EXPECT_EQ(name, "default") << "no bot is named " << name;
    }
    const std::map<std::string, double Bot_settings::*> doubles{
        {"city_worth", &Bot_settings::city_worth}, {"last_unit_worth", &Bot_settings::last_unit_worth}, {"least_value", &Bot_settings::least_value},
        {"least_shot_value", &Bot_settings::least_shot_value}, {"product_spread", &Bot_settings::product_spread}, {"product_keep_ratio", &Bot_settings::product_keep_ratio},
        {"disband_ratio", &Bot_settings::disband_ratio}, {"delay_worth", &Bot_settings::delay_worth}, {"least_road_value", &Bot_settings::least_road_value},
        {"least_bridge_value", &Bot_settings::least_bridge_value}, {"builder_ratio", &Bot_settings::builder_ratio}, {"crowded_worth", &Bot_settings::crowded_worth},
        {"crossing_risk", &Bot_settings::crossing_risk}, {"siege_force_ratio", &Bot_settings::siege_force_ratio}, {"air_bias", &Bot_settings::air_bias}, {"sea_bias", &Bot_settings::sea_bias},
        {"gun_bias", &Bot_settings::gun_bias}, {"armor_bias", &Bot_settings::armor_bias}, {"infantry_bias", &Bot_settings::infantry_bias}
    };
    const std::map<std::string, int Bot_settings::*> numbers{
        {"gather_distance", &Bot_settings::gather_distance}, {"gather_turns", &Bot_settings::gather_turns}, {"wait_distance", &Bot_settings::wait_distance},
        {"threat_distance", &Bot_settings::threat_distance}, {"remembered_turns", &Bot_settings::remembered_turns}, {"cities_per_builder", &Bot_settings::cities_per_builder},
        {"builder_turns", &Bot_settings::builder_turns}, {"siege_groups", &Bot_settings::siege_groups}, {"siege_fighters", &Bot_settings::siege_fighters},
        {"siege_guns", &Bot_settings::siege_guns}, {"cities_per_scout", &Bot_settings::cities_per_scout}, {"most_scouts", &Bot_settings::most_scouts},
        {"staging_distance", &Bot_settings::staging_distance}, {"explorers", &Bot_settings::explorers}, {"field_distance", &Bot_settings::field_distance}, {"road_turns", &Bot_settings::road_turns}
    };
    std::size_t start = name_end;
    while (start != std::string::npos) {
        const std::size_t end   = text.find(';', start + 1);
        const std::string part  = text.substr(start + 1, (end == std::string::npos) ? std::string::npos : (end - start - 1));
        const std::size_t equal = part.find('=');
        const std::string key   = part.substr(0, equal);
        const double      value = (equal != std::string::npos) ? std::atof(part.c_str() + equal + 1) : 0.0;
        if (doubles.contains(key)) {
            settings.*(doubles.at(key)) = value;
        } else if (numbers.contains(key)) {
            settings.*(numbers.at(key)) = static_cast<int>(value);
        } else if (key == "capturers") {
            settings.capturers = static_cast<Capturer_policy>(static_cast<unsigned int>(value));
        } else if (key == "garrison") {
            settings.garrison = static_cast<Garrison_policy>(static_cast<unsigned int>(value));
        } else if (key == "exploring") {
            settings.exploring = static_cast<Explore_policy>(static_cast<unsigned int>(value));
        } else if (key == "goals") {
            settings.goals = static_cast<Goal_policy>(static_cast<unsigned int>(value));
        } else if (key == "claims") {
            settings.claims = static_cast<Claim_policy>(static_cast<unsigned int>(value));
        } else if (key == "roads") {
            settings.roads = static_cast<Road_policy>(static_cast<unsigned int>(value));
        } else if (key == "fields") {
            settings.fields = static_cast<Field_policy>(static_cast<unsigned int>(value));
        } else if (key == "digging") {
            settings.digging = static_cast<Digging_policy>(static_cast<unsigned int>(value));
        } else if (key == "siege") {
            settings.siege = static_cast<Siege_policy>(static_cast<unsigned int>(value));
        } else if (key == "scouts") {
            settings.scouts = static_cast<Scout_policy>(static_cast<unsigned int>(value));
        } else if (key == "carriers") {
            settings.carriers = static_cast<Carrier_policy>(static_cast<unsigned int>(value));
        } else if (key == "escorts") {
            settings.escorts = static_cast<Escort_policy>(static_cast<unsigned int>(value));
        } else {
            ADD_FAILURE() << "no value of Bot_settings is named " << key;
        }
        start = end;
    }
    return settings;
}

// Bots by name against each other (doc/power_deluxe.md "Bot series"): POWER_DELUXE_BOTS has one name for each seat, separated by '|'; each seed
// is played once for each rotation of the seats. One JSON line per game goes to the file that POWER_DELUXE_MATCH_OUTPUT names.
class Bot_match : public testing::TestWithParam<Map_kind>
{
};

TEST_P(Bot_match, DISABLED_series)
{
    const char* const output_path = std::getenv("POWER_DELUXE_MATCH_OUTPUT");
    const char* const bots_text   = std::getenv("POWER_DELUXE_BOTS");
    ASSERT_NE(output_path, nullptr) << "POWER_DELUXE_MATCH_OUTPUT names the file of the results";
    ASSERT_NE(bots_text, nullptr) << "POWER_DELUXE_BOTS names the bots";
    std::ofstream output{output_path, std::ios::app};
    ASSERT_TRUE(output.good()) << output_path;
    std::vector<std::string>  names;
    std::vector<Bot_settings> bots;
    const std::string         text{bots_text};
    for (std::size_t start = 0; start <= text.size();) {
        const std::size_t end = std::min(text.find('|', start), text.size());
        names.push_back(text.substr(start, end - start));
        bots.push_back(find_named_settings(names.back()));
        start = end + 1;
    }
    ASSERT_FALSE(HasFailure());
    const int                player_count = static_cast<int>(bots.size());
    ASSERT_GE(player_count, 2);
    ASSERT_LE(player_count, max_player_count);
    const Map_kind           kind       = GetParam();
    const std::vector<Crowd> crowds     = make_comparison_crowds(kind);
    const int                first_seed = get_number("POWER_DELUXE_FIRST_SEED", 1);
    const int                seed_count = get_number("POWER_DELUXE_SEED_COUNT", 10);
    const int                turn_limit = get_number("POWER_DELUXE_TURN_LIMIT", 200);
    const auto name_of = [](const unit_t type) -> std::string { return get_tiles().get_unit_type(type).name; };
    for (int seed = first_seed; seed < (first_seed + seed_count); ++seed) {
        for (int rotation = 0; rotation < std::min(player_count, get_number("POWER_DELUXE_ROTATIONS", player_count)); ++rotation) {
            const uint64_t            game_seed = static_cast<uint64_t>(seed);
            std::vector<Bot_settings> settings;
            nlohmann::json            seats = nlohmann::json::array();
            for (int seat = 0; seat < player_count; ++seat) {
                const std::size_t bot = static_cast<std::size_t>((seat + rotation) % player_count);
                settings.push_back(bots[bot]);
                seats.push_back(names[bot]);
            }
            const Map       map        = make_comparison_map(kind, game_seed);
            Game_parameters parameters = make_comparison_parameters(kind, game_seed, map);
            if (kind == Map_kind::small_map) {
                parameters = make_small_parameters(game_seed, player_count);
            }
            Bot_game game;
            play_bots(map, parameters, player_count, game_seed, turn_limit, game, settings, crowds);
            ASSERT_FALSE(HasFatalFailure());
            std::vector<Player_count> counts;
            count_players(get_tiles(), game.final_state, counts);
            nlohmann::json line{
                {"map", c_str(kind)}, {"seed", seed}, {"rotation", rotation}, {"bots", seats}, {"winner", game.winner}, {"turn", game.turn}, {"refused", game.refused_count},
                {"contact", game.contact_turn}
            };
            for (std::size_t player = 0; player < static_cast<std::size_t>(player_count); ++player) {
                nlohmann::json built = nlohmann::json::object();
                nlohmann::json lost  = nlohmann::json::object();
                for (const std::pair<const unit_t, int>& entry : game.built[player]) { built[name_of(entry.first)] = entry.second; }
                for (const std::pair<const unit_t, int>& entry : game.lost[player])  { lost [name_of(entry.first)] = entry.second; }
                line["built"].push_back(built);
                line["lost"].push_back(lost);
                line["cities"].push_back(counts[player].cities);
                line["units"].push_back(counts[player].units);
                line["first_attack"].push_back(game.first_attack_turns[player]);
                line["attacks"].push_back(game.attack_counts[player]);
                line["longest_ms"].push_back(std::round(game.longest_decide_times[player] * 100.0) / 100.0);
                line["mean_ms"].push_back(std::round(game.decide_times[player] / std::max(1, game.decide_counts[player]) * 10000.0) / 10000.0);
                line["fields"].push_back(game.uses[player].built_counts[static_cast<std::size_t>(Building::field)]);
                line["roads"].push_back(game.uses[player].built_counts[static_cast<std::size_t>(Building::road)]);
                line["fortresses"].push_back(game.uses[player].built_counts[static_cast<std::size_t>(Building::fortress)]);
                line["hidden"].push_back(game.uses[player].hide_count);
                line["disbanded"].push_back(game.uses[player].disband_count);
                const Siege_counts& sieges = game.sieges[player];
                line["sieges"].push_back(nlohmann::json::array({sieges.started, sieges.ringed, sieges.taken, sieges.given_up, sieges.dropped, game.seen_sieges[player], game.seen_at_gather[player]}));
                line["scouts"].push_back(nlohmann::json::array({game.scouts[player].recruited, game.scouts[player].lost}));
            }
            nlohmann::json history = nlohmann::json::array();
            for (const std::array<int, max_player_count>& cities : game.city_history) {
                history.push_back(std::vector<int>(cities.begin(), cities.begin() + player_count));
            }
            line["city_history"] = history;
            output << line.dump() << "\n";
            output.flush();
            GTEST_LOG_(INFO) << c_str(kind) << " seed " << seed << " rotation " << rotation << ": winner " << game.winner << " in turn " << game.turn << describe_players(game.final_state);
        }
    }
}

INSTANTIATE_TEST_SUITE_P(
    Maps,
    Bot_match,
    testing::Values(Map_kind::small_map, Map_kind::continent, Map_kind::sea, Map_kind::river, Map_kind::strait, Map_kind::file, Map_kind::generated),
    [](const testing::TestParamInfo<Map_kind>& info) -> std::string {
        std::string name = c_str(info.param);
        std::replace(name.begin(), name.end(), ' ', '_');
        return name;
    }
);

} // namespace power_deluxe::test
