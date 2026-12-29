#include "matchups.hpp"

#include "combat.hpp"
#include "definition_hash.hpp"
#include "game_state.hpp"
#include "tiles.hpp"

#include "erhe_verify/verify.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <iterator>
#include <limits>
#include <optional>
#include <utility>

namespace power_deluxe {

namespace {

auto get_defender_terrain(const Tiles& tiles, const Matchups& matchups, const Terrain_class terrain_class, const unit_t defender) -> terrain_t
{
    const int city_size = tiles.get_unit_type(defender).city_size;
    if (city_size == 0) {
        return matchups.terrains[static_cast<std::size_t>(terrain_class)];
    }
    const std::optional<terrain_t> terrain = find_city_terrain(tiles, city_size);
    ERHE_VERIFY(terrain.has_value());
    return terrain.value();
}

auto make_destroyed_result(const double probability) -> Measure_result
{
    return Measure_result{
        .exact       = probability,
        .variance    = probability * (1.0 - probability),
        .usual_share = std::max(probability, 1.0 - probability)
    };
}

auto make_hit_points_result(const Duel_side_state& side) -> Measure_result
{
    Measure_result result{.exact = side.expected_hit_points};
    for (std::size_t i = 0; i < side.hit_points.size(); ++i) {
        const double deviation = static_cast<double>(i) - side.expected_hit_points;
        result.variance   += side.hit_points[i] * deviation * deviation;
        result.usual_share = std::max(result.usual_share, side.hit_points[i]);
    }
    return result;
}

// Two units next to each other, or two hexes apart with another one beside the target that sees it, and for each player
// one unit far away that keeps it in the game
class Arena
{
public:
    Arena(const Tiles& tiles, const uint64_t seed)
        : m_tiles{tiles}
    {
        constexpr int size = 16;
        m_state.map.reset(size, size);
        m_state.players.resize(2);
        m_state.turn   = m_state.parameters.protection_turn_count + 1;
        m_state.random = Random{seed};
    }

    void set_up(const Matchup& matchup)
    {
        m_state.map.set_terrain_tile(m_attacker_hex, m_tiles.get_terrain_tile_from_terrain(matchup.attacker_terrain));
        m_state.map.set_terrain_tile(m_defender_hex, m_tiles.get_terrain_tile_from_terrain(matchup.defender_terrain));
        m_state.units.clear();
        m_shots    = matchup.shots;
        m_attacker = m_state.add_unit(m_tiles, 0, matchup.attacker, (m_shots > 0) ? m_firing_hex : m_attacker_hex);
        m_defender = m_state.add_unit(m_tiles, 1, matchup.defender, m_defender_hex);
        if (m_shots > 0) {
            m_state.map.set_terrain_tile(m_firing_hex, m_tiles.get_terrain_tile_from_terrain(matchup.attacker_terrain));
            static_cast<void>(m_state.add_unit(m_tiles, 0, matchup.attacker, m_attacker_hex));
        }
        static_cast<void>(m_state.add_unit(m_tiles, 0, matchup.attacker, Tile_coordinate{8, 13}));
        static_cast<void>(m_state.add_unit(m_tiles, 1, matchup.attacker, Tile_coordinate{13, 8}));
        m_units = m_state.units;
    }

    void set_attacker_move_points(const int move_points)
    {
        m_units.front().move_points = move_points;
    }

    [[nodiscard]] auto fight() -> Command_result
    {
        m_state.units.assign(m_units.begin(), m_units.end());
        if (m_shots > 0) {
            return fire();
        }
        return execute(m_tiles, m_state, 0, Move_command{.unit = m_attacker, .target = m_defender_hex}, m_events);
    }

    [[nodiscard]] auto get_attacker_hit_points() const -> int { return get_hit_points(m_attacker); }
    [[nodiscard]] auto get_defender_hit_points() const -> int { return get_hit_points(m_defender); }

private:
    // Until nothing is left to fire at
    [[nodiscard]] auto fire() -> Command_result
    {
        for (int shot = 0; (shot < m_shots) && (m_state.find_unit(m_defender) != nullptr); ++shot) {
            const Command_result result = execute(m_tiles, m_state, 0, Ranged_attack_command{.unit = m_attacker, .target = m_defender_hex}, m_events);
            if (result != Command_result::ok) {
                return result;
            }
        }
        return Command_result::ok;
    }

    [[nodiscard]] auto get_hit_points(const unit_id_t id) const -> int
    {
        const Unit* unit = m_state.find_unit(id);
        return (unit != nullptr) ? unit->hit_points : 0;
    }

    const Tiles&            m_tiles;
    const Tile_coordinate   m_attacker_hex{2, 3};
    const Tile_coordinate   m_defender_hex{2, 2};
    const Tile_coordinate   m_firing_hex  {2, 4};
    int                     m_shots{0}; // 0: a close attack
    unit_id_t               m_attacker{no_unit_id};
    unit_id_t               m_defender{no_unit_id};
    Game_state              m_state;
    std::vector<Unit>       m_units; // before the fight
    std::vector<Game_event> m_events;
};

void simulate(Arena& arena, const int fight_count, Matchup& matchup)
{
    arena.set_up(matchup);
    matchup.rule = arena.fight();
    ERHE_VERIFY((matchup.rule == Command_result::ok) || (matchup.rule == Command_result::not_enough_move_points));

    // Also the fights that only the move points forbid
    arena.set_attacker_move_points(std::numeric_limits<int>::max());
    std::array<int64_t, battle_measure_count> sums{};
    for (int i = 0; i < fight_count; ++i) {
        const Command_result result = arena.fight();
        ERHE_VERIFY(result == Command_result::ok);
        const int attacker_hit_points = arena.get_attacker_hit_points();
        const int defender_hit_points = arena.get_defender_hit_points();
        sums[static_cast<std::size_t>(Battle_measure::attacker_destroyed )] += (attacker_hit_points == 0) ? 1 : 0;
        sums[static_cast<std::size_t>(Battle_measure::defender_destroyed )] += (defender_hit_points == 0) ? 1 : 0;
        sums[static_cast<std::size_t>(Battle_measure::attacker_hit_points)] += attacker_hit_points;
        sums[static_cast<std::size_t>(Battle_measure::defender_hit_points)] += defender_hit_points;
    }
    for (std::size_t i = 0; i < battle_measure_count; ++i) {
        matchup.measures[i].simulated = static_cast<double>(sums[i]) / static_cast<double>(fight_count);
    }
}

auto make_loss_json(const Production_loss& loss) -> nlohmann::json
{
    return nlohmann::json{{"destroyed", loss.destroyed}, {"damaged", loss.damaged}};
}

auto make_matchup_json(const Matchup& matchup) -> nlohmann::json
{
    nlohmann::json item{
        {"terrain_class",      c_str(matchup.terrain_class)},
        {"attacker",           matchup.attacker},
        {"defender",           matchup.defender},
        {"attacker_terrain",   matchup.attacker_terrain},
        {"defender_terrain",   matchup.defender_terrain},
        {"defender_can_stand", matchup.defender_can_stand},
        {"attack_allowed",     matchup.rule == Command_result::ok},
        {"attacker_loss",      make_loss_json(matchup.attacker_loss)},
        {"defender_loss",      make_loss_json(matchup.defender_loss)}
    };
    if (matchup.rule != Command_result::ok) {
        item["refusal"] = c_str(matchup.rule);
    }
    for (std::size_t i = 0; i < battle_measure_count; ++i) {
        const char* name = c_str(static_cast<Battle_measure>(i));
        item["exact"    ][name] = matchup.measures[i].exact;
        item["simulated"][name] = matchup.measures[i].simulated;
    }
    return item;
}

auto make_type_json(const Tiles& tiles, const unit_t type) -> nlohmann::json
{
    const Unit_type& unit_type = tiles.get_unit_type(type);
    return nlohmann::json{
        {"type",            type},
        {"name",            unit_type.name},
        {"battle_type",     Battle_type::c_str(unit_type.battle_type)},
        {"tech_level",      unit_type.tech_level},
        {"production_time", unit_type.production_time},
        {"hit_points",      unit_type.hit_points},
        {"city_size",       unit_type.city_size}
    };
}

}

auto c_str(const Battle_measure measure) -> const char*
{
    switch (measure) {
        case Battle_measure::attacker_destroyed:  return "attacker_destroyed";
        case Battle_measure::defender_destroyed:  return "defender_destroyed";
        case Battle_measure::attacker_hit_points: return "attacker_hit_points";
        case Battle_measure::defender_hit_points: return "defender_hit_points";
        default:                                  return "?";
    }
}

namespace {

[[nodiscard]] auto find_matchup(const std::vector<Matchup>& matchups, const Terrain_class terrain_class, const unit_t attacker, const unit_t defender) -> const Matchup*
{
    const std::array<unsigned int, 3> key{
        static_cast<unsigned int>(terrain_class), static_cast<unsigned int>(attacker), static_cast<unsigned int>(defender)
    };
    const auto get_key = [](const Matchup& matchup) -> std::array<unsigned int, 3> {
        return {
            static_cast<unsigned int>(matchup.terrain_class), static_cast<unsigned int>(matchup.attacker), static_cast<unsigned int>(matchup.defender)
        };
    };
    const std::vector<Matchup>::const_iterator i = std::lower_bound(
        matchups.begin(),
        matchups.end(),
        key,
        [&get_key](const Matchup& matchup, const std::array<unsigned int, 3>& value) -> bool { return get_key(matchup) < value; }
    );
    return ((i != matchups.end()) && (get_key(*i) == key)) ? &*i : nullptr;
}

}

auto Matchups::find(const Terrain_class terrain_class, const unit_t attacker, const unit_t defender) const -> const Matchup*
{
    return find_matchup(matchups, terrain_class, attacker, defender);
}

auto Matchups::find_ranged(const Terrain_class terrain_class, const unit_t attacker, const unit_t defender) const -> const Matchup*
{
    return find_matchup(ranged_matchups, terrain_class, attacker, defender);
}

namespace {

[[nodiscard]] auto make_matchup(const Terrain_class terrain_class, const Duel& duel, const Tiles& tiles, const Duel_prediction& prediction) -> Matchup
{
    const Duel_round_state& state = prediction.get_result();
    return Matchup{
        .terrain_class      = terrain_class,
        .attacker           = duel.attacker.type,
        .defender           = duel.defender.type,
        .attacker_terrain   = duel.attacker_terrain,
        .defender_terrain   = duel.defender_terrain,
        .shots              = (duel.kind == Attack_kind::ranged) ? duel.shots : 0,
        .defender_can_stand = can_stand(tiles.get_unit_type(duel.defender.type), tiles.get_terrain_type(duel.defender_terrain)),
        .measures           = {
            make_destroyed_result (state.attacker.destroyed),
            make_destroyed_result (state.defender.destroyed),
            make_hit_points_result(state.attacker),
            make_hit_points_result(state.defender)
        },
        .attacker_loss      = prediction.attacker_loss,
        .defender_loss      = prediction.defender_loss
    };
}

}

auto run_matchups(const Tiles& tiles, const int fight_count, const uint64_t seed) -> Matchups
{
    Matchups result;
    result.seed        = seed;
    result.fight_count = fight_count;
    const std::optional<Battle_terrains> terrains = find_battle_terrains(tiles);
    ERHE_VERIFY(terrains.has_value());
    result.terrains   = terrains.value();
    Battle_types battle_types = collect_battle_types(tiles);
    result.types      = std::move(battle_types.units);
    result.city_types = std::move(battle_types.cities);
    std::copy_if(
        result.types.begin(), result.types.end(), std::back_inserter(result.ranged_types),
        [&tiles](const unit_t type) -> bool { return has_ranged_attack(tiles.get_unit_type(type), Unit_mode::normal); }
    );

    Arena           arena       {tiles, seed};
    Arena           ranged_arena{tiles, seed}; // of its own, so that the random numbers of the close attacks stay
    Battle_oracle   oracle{tiles};
    Duel_prediction prediction;
    for (std::size_t class_index = 0; class_index < terrain_class_count; ++class_index) {
        const Terrain_class terrain_class = static_cast<Terrain_class>(class_index);
        std::vector<unit_t> defenders     = result.types;
        if (terrain_class == Terrain_class::city) {
            defenders.insert(defenders.end(), result.city_types.begin(), result.city_types.end());
            std::sort(defenders.begin(), defenders.end());
        }
        for (const unit_t attacker : result.types) {
            const terrain_t attacker_terrain = result.terrains[static_cast<std::size_t>(get_open_terrain_class(tiles, result.terrains, attacker))];
            for (const unit_t defender : defenders) {
                const terrain_t defender_terrain = get_defender_terrain(tiles, result, terrain_class, defender);
                Duel            duel{
                    .attacker         = make_new_battle_unit(tiles, attacker),
                    .defender         = make_new_battle_unit(tiles, defender),
                    .attacker_terrain = attacker_terrain,
                    .defender_terrain = defender_terrain,
                    .attacker_city    = City_state::free, // the simulated hexes hold no city beside the unit
                    .defender_city    = City_state::free
                };
                oracle.predict(duel, prediction);
                Matchup matchup = make_matchup(terrain_class, duel, tiles, prediction);
                simulate(arena, fight_count, matchup);
                result.matchups.push_back(matchup);
                if (!has_ranged_attack(tiles.get_unit_type(attacker), Unit_mode::normal)) {
                    continue;
                }
                duel.kind  = Attack_kind::ranged;
                duel.shots = get_shots_in_turn(tiles.get_unit_type(attacker), Unit_mode::normal);
                oracle.predict(duel, prediction);
                Matchup ranged_matchup = make_matchup(terrain_class, duel, tiles, prediction);
                simulate(ranged_arena, fight_count, ranged_matchup);
                result.ranged_matchups.push_back(ranged_matchup);
            }
        }
    }
    return result;
}

auto make_matchups_json(const Tiles& tiles, const Matchups& matchups) -> std::string
{
    nlohmann::json json;
    json["definition_hash"] = std::to_string(get_definition_hash(tiles));
    json["rules_version"]   = rules_version;
    json["seed"]            = std::to_string(matchups.seed);
    json["fight_count"]     = matchups.fight_count;
    for (std::size_t i = 0; i < terrain_class_count; ++i) {
        const Terrain_type& terrain_type = tiles.get_terrain_type(matchups.terrains[i]);
        json["terrains"][c_str(static_cast<Terrain_class>(i))] = nlohmann::json{
            {"terrain", matchups.terrains[i]}, {"name", terrain_type.name}, {"defence_bonus", terrain_type.defence_bonus}
        };
    }
    for (const unit_t type : matchups.types) {
        json["types"].push_back(make_type_json(tiles, type));
    }
    for (const unit_t type : matchups.city_types) {
        json["types"].push_back(make_type_json(tiles, type));
    }
    for (const Matchup& matchup : matchups.matchups) {
        json["matchups"].push_back(make_matchup_json(matchup));
    }
    for (const Matchup& matchup : matchups.ranged_matchups) {
        json["ranged_matchups"].push_back(make_matchup_json(matchup));
        json["ranged_matchups"].back()["shots"] = matchup.shots;
    }
    return json.dump(1);
}

} // namespace power_deluxe
