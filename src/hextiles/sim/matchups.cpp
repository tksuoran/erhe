#include "matchups.hpp"

#include "definition_hash.hpp"
#include "game_state.hpp"
#include "tiles.hpp"

#include "erhe_verify/verify.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <functional>
#include <limits>

namespace hextiles {

namespace {

constexpr uint32_t ground_bits = (1u << Movement_type::bit_light_ground) | (1u << Movement_type::bit_heavy_ground);
constexpr uint32_t ship_bits   =
    (1u << Movement_type::bit_light_sea) | (1u << Movement_type::bit_heavy_sea) | (1u << Movement_type::bit_underwater);

// Whether maps have it without a map editor; cities are placed by the game
auto is_generated(const Terrain_type& terrain_type) -> bool
{
    return (terrain_type.generate_elevation != 0) || (terrain_type.generate_base != 0);
}

auto is_land(const Terrain_type& terrain_type) -> bool
{
    return
        is_generated(terrain_type) &&
        (terrain_type.city_size == 0) &&
        ((terrain_type.move_type_allow_mask & ground_bits) == ground_bits) &&
        ((terrain_type.move_type_allow_mask & ship_bits) == 0u);
}

auto is_water(const Terrain_type& terrain_type) -> bool
{
    return
        is_generated(terrain_type) &&
        (terrain_type.city_size == 0) &&
        ((terrain_type.move_type_allow_mask & ship_bits) == ship_bits) &&
        ((terrain_type.move_type_allow_mask & ground_bits) == 0u);
}

auto is_city_site(const Terrain_type& terrain_type) -> bool
{
    return terrain_type.city_size > 0;
}

// The lowest defense bonus, and of these the most common in generated maps
auto is_more_open(const Terrain_type& lhs, const Terrain_type& rhs) -> bool
{
    if (lhs.defence_bonus != rhs.defence_bonus) {
        return lhs.defence_bonus < rhs.defence_bonus;
    }
    return lhs.generate_ratio > rhs.generate_ratio;
}

auto is_more_defensive(const Terrain_type& lhs, const Terrain_type& rhs) -> bool
{
    return lhs.defence_bonus > rhs.defence_bonus;
}

using Terrain_filter = std::function<bool(const Terrain_type&)>;
using Terrain_order  = std::function<bool(const Terrain_type&, const Terrain_type&)>;

// The first by the order, with the lowest index among equal ones
auto find_terrain(const Tiles& tiles, const Terrain_filter& filter, const Terrain_order& is_better) -> terrain_t
{
    terrain_t best = -1;
    for (terrain_t terrain = 0; terrain < static_cast<terrain_t>(tiles.get_terrain_type_count()); ++terrain) {
        const Terrain_type& terrain_type = tiles.get_terrain_type(terrain);
        if (filter(terrain_type) && ((best < 0) || is_better(terrain_type, tiles.get_terrain_type(best)))) {
            best = terrain;
        }
    }
    ERHE_VERIFY(best >= 0);
    return best;
}

auto get_defender_terrain(const Tiles& tiles, const Matchups& matchups, const Terrain_class terrain_class, const unit_t defender) -> terrain_t
{
    const int city_size = tiles.get_unit_type(defender).city_size;
    if (city_size == 0) {
        return matchups.terrains[static_cast<std::size_t>(terrain_class)];
    }
    return find_terrain(
        tiles,
        [city_size](const Terrain_type& terrain_type) -> bool { return terrain_type.city_size == city_size; },
        is_more_defensive
    );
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

// Two units next to each other, and for each player one unit far away that keeps it in the game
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
        m_attacker = m_state.add_unit(m_tiles, 0, matchup.attacker, m_attacker_hex);
        m_defender = m_state.add_unit(m_tiles, 1, matchup.defender, m_defender_hex);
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
        return execute(m_tiles, m_state, 0, Move_command{.unit = m_attacker, .target = m_defender_hex}, m_events);
    }

    [[nodiscard]] auto get_attacker_hit_points() const -> int { return get_hit_points(m_attacker); }
    [[nodiscard]] auto get_defender_hit_points() const -> int { return get_hit_points(m_defender); }

private:
    [[nodiscard]] auto get_hit_points(const unit_id_t id) const -> int
    {
        const Unit* unit = m_state.find_unit(id);
        return (unit != nullptr) ? unit->hit_points : 0;
    }

    const Tiles&            m_tiles;
    const Tile_coordinate   m_attacker_hex{2, 3};
    const Tile_coordinate   m_defender_hex{2, 2};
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

auto c_str(const Terrain_class terrain_class) -> const char*
{
    switch (terrain_class) {
        case Terrain_class::open:      return "open";
        case Terrain_class::defensive: return "defensive";
        case Terrain_class::city:      return "city";
        case Terrain_class::water:     return "water";
        default:                       return "?";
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

auto Matchups::find(const Terrain_class terrain_class, const unit_t attacker, const unit_t defender) const -> const Matchup*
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

auto can_stand(const Unit_type& unit_type, const Terrain_type& terrain_type) -> bool
{
    return (unit_type.city_size > 0) ? (terrain_type.city_size > 0) : ((terrain_type.move_type_allow_mask & unit_type.move_type_bits) != 0u);
}

auto get_open_terrain_class(const Tiles& tiles, const Matchups& matchups, const unit_t type) -> Terrain_class
{
    const Terrain_type& open = tiles.get_terrain_type(matchups.terrains[static_cast<std::size_t>(Terrain_class::open)]);
    return can_stand(tiles.get_unit_type(type), open) ? Terrain_class::open : Terrain_class::water;
}

auto run_matchups(const Tiles& tiles, const int fight_count, const uint64_t seed) -> Matchups
{
    Matchups result;
    result.seed        = seed;
    result.fight_count = fight_count;
    result.terrains    = {
        find_terrain(tiles, is_land,      is_more_open),
        find_terrain(tiles, is_land,      is_more_defensive),
        find_terrain(tiles, is_city_site, is_more_defensive),
        find_terrain(tiles, is_water,     is_more_open)
    };
    for (unit_t type = 0; type < static_cast<unit_t>(tiles.get_unit_type_count()); ++type) {
        const Unit_type& unit_type = tiles.get_unit_type(type);
        if (unit_type.hit_points <= 0) {
            continue; // a placeholder
        }
        if (unit_type.city_size > 0) {
            result.city_types.push_back(type);
        } else if (can_be_produced(unit_type)) {
            result.types.push_back(type);
        }
    }

    Arena           arena{tiles, seed};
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
            const terrain_t attacker_terrain = result.terrains[static_cast<std::size_t>(get_open_terrain_class(tiles, result, attacker))];
            for (const unit_t defender : defenders) {
                const terrain_t defender_terrain = get_defender_terrain(tiles, result, terrain_class, defender);
                oracle.predict(
                    Duel{
                        .attacker         = make_new_battle_unit(tiles, attacker),
                        .defender         = make_new_battle_unit(tiles, defender),
                        .attacker_terrain = attacker_terrain,
                        .defender_terrain = defender_terrain
                    },
                    prediction
                );
                const Duel_round_state& state = prediction.get_result();
                Matchup                 matchup{
                    .terrain_class      = terrain_class,
                    .attacker           = attacker,
                    .defender           = defender,
                    .attacker_terrain   = attacker_terrain,
                    .defender_terrain   = defender_terrain,
                    .defender_can_stand = can_stand(tiles.get_unit_type(defender), tiles.get_terrain_type(defender_terrain)),
                    .measures           = {
                        make_destroyed_result (state.attacker.destroyed),
                        make_destroyed_result (state.defender.destroyed),
                        make_hit_points_result(state.attacker),
                        make_hit_points_result(state.defender)
                    },
                    .attacker_loss      = prediction.attacker_loss,
                    .defender_loss      = prediction.defender_loss
                };
                simulate(arena, fight_count, matchup);
                result.matchups.push_back(matchup);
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
        json["matchups"].push_back(std::move(item));
    }
    return json.dump(1);
}

} // namespace hextiles
