#include "matchup_summary.hpp"

#include "battle_terrain.hpp"
#include "combat.hpp"
#include "exchange.hpp"
#include "game_state.hpp"
#include "matchups.hpp"
#include "tiles.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <iterator>
#include <span>
#include <vector>

namespace power_deluxe {

namespace {

constexpr int technology_band_width = 15; // after the starting technology
constexpr int max_listed_cycles     = 12;

class Technology_band
{
public:
    int first{0};
    int last {0};
};

class Cycle
{
public:
    std::array<unit_t, 3> types   {};
    double                weakest {0.0}; // the lowest ratio of the three
};

class Summary
{
public:
    Summary(const Tiles& tiles, const Matchups& matchups)
        : m_tiles   {tiles}
        , m_matchups{matchups}
    {
        int last_level = 0;
        for (const unit_t type : matchups.types) {
            last_level = std::max(last_level, tiles.get_unit_type(type).tech_level);
        }
        Technology_band band{.first = 0, .last = Game_parameters{}.starting_technology};
        m_bands.push_back(band);
        while (band.last < last_level) {
            band = Technology_band{.first = band.last + 1, .last = band.last + technology_band_width};
            m_bands.push_back(band);
        }
        // The last band would be almost empty when only a few levels are left
        if ((m_bands.size() > 2) && ((last_level - m_bands.back().first) < (technology_band_width / 2))) {
            m_bands.pop_back();
        }
        m_bands.back().last = last_level;
        fill_exchanges();
    }

    auto make() -> std::string
    {
        add_introduction();
        add_heading("Simulated fights against the exact values");
        add_agreement(m_matchups.matchups);
        add_heading("Simulated shots against the exact values");
        add("Two hexes apart, all shots of one turn.\n\n");
        add_agreement(m_matchups.ranged_matchups);
        add_types();
        add_ratio_table();
        add_counters();
        add_groups();
        add_cycles();
        add_terrain();
        add_cities();
        add_shots();
        add_refusals();
        return m_text;
    }

private:
    template <typename... Args>
    void add(fmt::format_string<Args...> format, Args&&... args)
    {
        fmt::format_to(std::back_inserter(m_text), format, std::forward<Args>(args)...);
    }

    void add_heading(const char* text)
    {
        add("\n## {}\n\n", text);
    }

    [[nodiscard]] auto get_type(const unit_t type) const -> const Unit_type&
    {
        return m_tiles.get_unit_type(type);
    }

    [[nodiscard]] auto get_names(std::span<const unit_t> types) const -> std::string
    {
        std::string names;
        for (const unit_t type : types) {
            names += names.empty() ? "" : ", ";
            names += get_type(type).name;
        }
        return names.empty() ? "none" : names;
    }

    [[nodiscard]] auto get_types(const int first_technology, const int last_technology) const -> std::vector<unit_t>
    {
        std::vector<unit_t> types;
        for (const unit_t type : m_matchups.types) {
            const int level = get_type(type).tech_level;
            if ((level >= first_technology) && (level <= last_technology)) {
                types.push_back(type);
            }
        }
        return types;
    }

    [[nodiscard]] auto get_matchup(const Terrain_class terrain_class, const unit_t attacker, const unit_t defender) const -> const Matchup&
    {
        return *m_matchups.find(terrain_class, attacker, defender);
    }

    [[nodiscard]] auto get_open_matchup(const unit_t attacker, const unit_t defender) const -> const Matchup&
    {
        return get_matchup(get_open_terrain_class(m_tiles, m_matchups.terrains, defender), attacker, defender);
    }

    [[nodiscard]] static auto get_losses(const Matchup& matchup) -> Duel_losses
    {
        return Duel_losses{.attacker = matchup.attacker_loss, .defender = matchup.defender_loss};
    }

    // With each defender on the open terrain it can enter
    void fill_exchanges()
    {
        m_exchanges.reset(m_tiles, m_matchups.types);
        for (const unit_t type : m_matchups.types) {
            for (const unit_t other : m_matchups.types) {
                const Duel_losses attack = get_losses(get_open_matchup(type,  other));
                const Duel_losses reply  = get_losses(get_open_matchup(other, type));
                m_exchanges.set(type, other, make_exchange(get_type(type), get_type(other), attack, reply));
            }
        }
    }

    [[nodiscard]] auto is_ship(const unit_t type) const -> bool
    {
        return get_open_terrain_class(m_tiles, m_matchups.terrains, type) == Terrain_class::water;
    }

    [[nodiscard]] auto get_land_and_air_types() const -> std::vector<unit_t>
    {
        std::vector<unit_t> types = m_matchups.types;
        std::erase_if(types, [this](const unit_t type) -> bool { return is_ship(type); });
        return types;
    }

    void add_introduction()
    {
        add("# Power Deluxe: every type against every type\n\n");
        add("Ranged attacks have a section of their own; everything else is about close attacks.\n\n");
        add("This is about single fights: one new unit attacks one new unit (experience {}, full hit points). It says\n", initial_experience);
        add("nothing of speed, fuel, vision, cargo, stacks and mixed types. Capturing cities matters for the worth of a\n");
        add("type, but no part of this measures it.\n\n");
        add("Losses are in production time: all of it for a destroyed unit, and for a survivor the share of its hit points\n");
        add("that it lost. A fight of two types is the attack of each one on the other, with the defender on open terrain\n");
        add("that it can enter. Its ratio is the production time destroyed for each one lost. A type beats another with a\n");
        add("ratio of {} or more; a fight in which both lose less than {:.0f} % of a unit says nothing.\n\n", beats_ratio, 100.0 * least_loss_share);
        for (std::size_t i = 0; i < terrain_class_count; ++i) {
            const Terrain_type& terrain_type = m_tiles.get_terrain_type(m_matchups.terrains[i]);
            add(
                "- {}: {} (terrain {}, defense bonus {})\n",
                c_str(static_cast<Terrain_class>(i)), terrain_type.name, m_matchups.terrains[i], terrain_type.defence_bonus
            );
        }
        add("\nAttackers stand on open land, or on open water when they cannot enter that. A city stands on the terrain of\nits size.\n");
    }

    void add_agreement(const std::span<const Matchup> matchups)
    {
        const double n = static_cast<double>(m_matchups.fight_count);
        add("{} matchups with {} fights each, seed {}. Deviations are in units of the sampling error. Values that almost\n", matchups.size(), m_matchups.fight_count, m_matchups.seed);
        add("always are the same have no normal sampling error and are compared as a sum.\n\n");
        add("{:<20} {:>8} {:>12} {:>12} {:>8} {:>8}\n", "measure", "compared", "mean square", "largest", "above 2", "above 3");
        int    certain_count       = 0;
        int    certain_wrong_count = 0;
        double rare_expected       = 0.0;
        double rare_simulated      = 0.0;
        int    rare_count          = 0;
        for (std::size_t i = 0; i < battle_measure_count; ++i) {
            const Battle_measure measure     = static_cast<Battle_measure>(i);
            const bool           is_share    = (measure == Battle_measure::attacker_destroyed) || (measure == Battle_measure::defender_destroyed);
            int                  count       = 0;
            int                  above_2     = 0;
            int                  above_3     = 0;
            double               largest     = 0.0;
            double               square_sum  = 0.0;
            for (const Matchup& matchup : matchups) {
                const Measure_result& result = matchup.measures[i];
                if (result.usual_share >= 1.0) {
                    ++certain_count;
                    certain_wrong_count += (std::abs(result.simulated - result.exact) > 1e-9) ? 1 : 0;
                    continue;
                }
                if (((1.0 - result.usual_share) * n) < 10.0) {
                    if (is_share) {
                        const bool is_rare = result.exact < 0.5; // else the survival is
                        ++rare_count;
                        rare_expected  += n * (is_rare ? result.exact     : (1.0 - result.exact));
                        rare_simulated += n * (is_rare ? result.simulated : (1.0 - result.simulated));
                    }
                    continue;
                }
                const double deviation = std::abs(result.simulated - result.exact) / std::sqrt(result.variance / n);
                ++count;
                above_2    += (deviation > 2.0) ? 1 : 0;
                above_3    += (deviation > 3.0) ? 1 : 0;
                largest     = std::max(largest, deviation);
                square_sum += deviation * deviation;
            }
            if (count == 0) {
                continue;
            }
            add(
                "{:<20} {:>8} {:>12.3f} {:>12.2f} {:>7.2f}% {:>7.2f}%\n",
                c_str(measure), count, square_sum / count, largest, (100.0 * above_2) / count, (100.0 * above_3) / count
            );
        }
        add("{:<20} {:>8} {:>12.3f} {:>12} {:>7.2f}% {:>7.2f}%\n\n", "expected", "", 1.0, "", 4.55, 0.27);
        add("Values without any chance: {}, of which {} differ.\n", certain_count, certain_wrong_count);
        add("Rare outcomes of {} matchups: {:.1f} expected, {:.0f} simulated, {:.2f} sampling errors apart.\n",
            rare_count, rare_expected, rare_simulated, (rare_simulated - rare_expected) / std::sqrt(std::max(1.0, rare_expected)));
    }

    void add_types()
    {
        add_heading("Types");
        add("Attack and defense are against air, ground, sea and underwater. LG and CA are the modifiers of the attack on\n");
        add("light ground and on city terrain, in tenths. A type without city strikes is struck in an owned\ncity and does not strike; the cities here have no owner, so it does.\n\n");
        add(
            "{:>2} {:<14} {:<10} {:>4} {:>4} {:>3} {:>4}  {:>2} {:>2} {:>2} {:>2}  {:>2} {:>2} {:>2} {:>2}  {:>2} {:>2}  {}\n",
            "#", "name", "battle", "tech", "time", "hp", "move", "a", "g", "s", "u", "a", "g", "s", "u", "LG", "CA", "strikes in an owned city"
        );
        for (const unit_t type : m_matchups.types) {
            const Unit_type& t = get_type(type);
            add(
                "{:>2} {:<14} {:<10} {:>4} {:>4} {:>3} {:>4}  {:>2} {:>2} {:>2} {:>2}  {:>2} {:>2} {:>2} {:>2}  {:>2} {:>2}  {}\n",
                type, t.name, Battle_type::c_str(t.battle_type), t.tech_level, t.production_time, t.hit_points, get_mode_values(t, Unit_mode::normal).move_points,
                t.attack[0], t.attack[1], t.attack[2], t.attack[3], t.defense[0], t.defense[1], t.defense[2], t.defense[3],
                t.city_light_ground_modifier, t.city_attack_modifier,
                ((t.flags & (1u << Unit_flags::bit_city_defense)) != 0u) ? "yes" : "no"
            );
        }
    }

    void add_ratio_table()
    {
        add_heading("Ratio of the row type against the column type");
        add("A point: neither is hurt. 99: 99 or more.\n\n{:<18}", "");
        for (const unit_t type : m_matchups.types) {
            add(" {:>4}", type);
        }
        add("\n");
        for (const unit_t type : m_matchups.types) {
            add("{:>2} {:<15}", type, get_type(type).name);
            for (const unit_t other : m_matchups.types) {
                const Exchange& exchange = m_exchanges.get(type, other);
                if (exchange.is_harmless) {
                    add(" {:>4}", ".");
                } else {
                    const double ratio = get_ratio(exchange);
                    add(" {:>4}", (ratio < 9.95) ? fmt::format("{:.1f}", ratio) : fmt::format("{:.0f}", ratio));
                }
            }
            add("\n");
        }
    }

    void add_counters()
    {
        add_heading("What beats what");
        for (const unit_t type : m_matchups.types) {
            std::vector<unit_t> beats;
            std::vector<unit_t> beaten_by;
            for (const unit_t other : m_matchups.types) {
                if (m_exchanges.is_beaten(other, type)) {
                    beats.push_back(other);
                }
                if (m_exchanges.is_beaten(type, other)) {
                    beaten_by.push_back(other);
                }
            }
            add("- {} (technology {})\n  - beats {}: {}\n", get_type(type).name, get_type(type).tech_level, beats.size(), get_names(beats));
            add("  - beaten by {}: {}\n", beaten_by.size(), get_names(beaten_by));
        }

        add_heading("Best counter by ratio");
        add("The type with the highest ratio, and of those with {:.0f} or more the one with the highest return.\n\n", highest_ratio);
        const std::vector<unit_t> not_best_by_ratio = add_best_counters(Counter_measure::ratio);
        add_heading("Best counter by return");
        add("The return is the production time destroyed less the one lost, for each production time the type costs.\n\n");
        const std::vector<unit_t> not_best_by_return = add_best_counters(Counter_measure::production_return);
        std::vector<unit_t>       not_best;
        std::set_intersection(
            not_best_by_ratio .begin(), not_best_by_ratio .end(),
            not_best_by_return.begin(), not_best_by_return.end(),
            std::back_inserter(not_best)
        );
        add("\nNobody's best counter by any of the two: {}\n", get_names(not_best));
    }

    // Returns the types that are the best in no column, ordered
    [[nodiscard]] auto add_best_counters(const Counter_measure measure) -> std::vector<unit_t>
    {
        std::vector<std::vector<unit_t>> columns;
        add("{:<15}", "technology");
        for (const Technology_band& band : m_bands) {
            columns.push_back(get_types(0, band.last));
            add(" {:<19}", fmt::format("up to {}", band.last));
        }
        columns.push_back(get_land_and_air_types());
        add(" {:<19}\n", "all without ships");

        std::vector<unit_t> unused = m_matchups.types;
        for (const unit_t type : m_matchups.types) {
            add("{:<15}", get_type(type).name);
            for (const std::vector<unit_t>& column : columns) {
                if (std::find(column.begin(), column.end(), type) == column.end()) {
                    add(" {:<19}", "-");
                    continue;
                }
                const unit_t counter = m_exchanges.find_best_counter(measure, type, column);
                if (counter == Unit_none) {
                    add(" {:<19}", "nothing");
                    continue;
                }
                add(" {:<19}", fmt::format("{} {:.1f}", get_type(counter).name, m_exchanges.get_counter_value(measure, counter, type)[0]));
                std::erase(unused, counter);
            }
            add("\n");
        }
        add("\nNobody's best counter in any column: {}\n", get_names(unused));
        return unused;
    }

    void add_extremes(const std::string& label, std::span<const unit_t> types)
    {
        if (types.size() < 2) {
            return;
        }
        std::vector<unit_t> dominant;
        std::vector<unit_t> dominated;
        std::vector<unit_t> unbeaten;
        std::vector<unit_t> winless;
        for (const unit_t type : types) {
            std::size_t wins   = 0;
            std::size_t losses = 0;
            for (const unit_t other : types) {
                wins   += m_exchanges.is_beaten(other, type) ? 1 : 0;
                losses += m_exchanges.is_beaten(type, other) ? 1 : 0;
            }
            const std::size_t other_count = types.size() - 1;
            if (wins == other_count) {
                dominant.push_back(type);
            } else if (losses == 0) {
                unbeaten.push_back(type);
            }
            if (losses == other_count) {
                dominated.push_back(type);
            } else if (wins == 0) {
                winless.push_back(type);
            }
        }
        add("- {} ({} types): beats all: {}; loses to all: {}", label, types.size(), get_names(dominant), get_names(dominated));
        add("; also never beaten: {}; also beats none: {}\n", get_names(unbeaten), get_names(winless));
    }

    void add_groups()
    {
        add_heading("Types that dominate or are dominated within their battle type");
        const auto add_band = [this](const int first, const int last, const std::string& label) -> void {
            for (uint32_t battle_type = 0; battle_type < Battle_type::bit_city; ++battle_type) {
                std::vector<unit_t> types = get_types(first, last);
                std::erase_if(types, [this, battle_type](const unit_t type) -> bool { return get_type(type).battle_type != battle_type; });
                add_extremes(fmt::format("{}, {}", Battle_type::c_str(battle_type), label), types);
            }
        };
        for (const Technology_band& band : m_bands) {
            add_band(band.first, band.last, fmt::format("technology {} - {}", band.first, band.last));
        }
        add("\nAmong all that the technology gives:\n\n");
        for (std::size_t i = 1; i < m_bands.size(); ++i) {
            add_band(0, m_bands[i].last, fmt::format("technology up to {}", m_bands[i].last));
        }
        add("\nAgainst the types of all battle types:\n\n");
        for (const Technology_band& band : m_bands) {
            add_extremes(fmt::format("all, technology up to {}", band.last), get_types(0, band.last));
        }
        add_extremes("all without ships", get_land_and_air_types());
    }

    void add_cycles(const std::string& label, std::span<const unit_t> types)
    {
        std::vector<Cycle> cycles;
        for (std::size_t i = 0; i < types.size(); ++i) {
            for (std::size_t j = i + 1; j < types.size(); ++j) {
                for (std::size_t k = i + 1; k < types.size(); ++k) {
                    if ((k == j) || !m_exchanges.is_beaten(types[j], types[i]) || !m_exchanges.is_beaten(types[k], types[j]) || !m_exchanges.is_beaten(types[i], types[k])) {
                        continue;
                    }
                    const double weakest = std::min({
                        get_ratio(m_exchanges.get(types[i], types[j])),
                        get_ratio(m_exchanges.get(types[j], types[k])),
                        get_ratio(m_exchanges.get(types[k], types[i]))
                    });
                    cycles.push_back(Cycle{.types = {types[i], types[j], types[k]}, .weakest = weakest});
                }
            }
        }
        std::stable_sort(cycles.begin(), cycles.end(), [](const Cycle& lhs, const Cycle& rhs) -> bool { return lhs.weakest > rhs.weakest; });
        add("- {}: {} cycles of three; {}\n", label, cycles.size(), get_longer_cycles(types));
        for (std::size_t i = 0; i < std::min<std::size_t>(cycles.size(), max_listed_cycles); ++i) {
            const std::array<unit_t, 3>& t = cycles[i].types;
            add(
                "  - {} > {} > {} > {} (ratios {:.1f}, {:.1f}, {:.1f})\n",
                get_type(t[0]).name, get_type(t[1]).name, get_type(t[2]).name, get_type(t[0]).name,
                get_ratio(m_exchanges.get(t[0], t[1])), get_ratio(m_exchanges.get(t[1], t[2])), get_ratio(m_exchanges.get(t[2], t[0]))
            );
        }
    }

    // Types are in a common cycle of any length when each reaches the other by "beats"
    [[nodiscard]] auto get_longer_cycles(std::span<const unit_t> types) const -> std::string
    {
        const std::size_t count = types.size();
        std::vector<char> reaches(count * count, 0);
        for (std::size_t i = 0; i < count; ++i) {
            for (std::size_t j = 0; j < count; ++j) {
                reaches[(i * count) + j] = m_exchanges.is_beaten(types[j], types[i]) ? 1 : 0;
            }
        }
        for (std::size_t via = 0; via < count; ++via) {
            for (std::size_t i = 0; i < count; ++i) {
                for (std::size_t j = 0; j < count; ++j) {
                    if ((reaches[(i * count) + via] != 0) && (reaches[(via * count) + j] != 0)) {
                        reaches[(i * count) + j] = 1;
                    }
                }
            }
        }
        std::string       text;
        std::vector<char> is_listed(count, 0);
        for (std::size_t i = 0; i < count; ++i) {
            std::vector<unit_t> group;
            for (std::size_t j = i; j < count; ++j) {
                if ((is_listed[j] == 0) && (reaches[(i * count) + j] != 0) && (reaches[(j * count) + i] != 0)) {
                    is_listed[j] = 1;
                    group.push_back(types[j]);
                }
            }
            if (group.size() >= 3) {
                text += fmt::format("{}in one web of cycles: {}", text.empty() ? "" : "; ", get_names(group));
            }
        }
        return text.empty() ? "no cycle of any length" : text;
    }

    void add_cycles()
    {
        add_heading("Counter cycles");
        add("a > b: a beats b. The cycles with the highest weakest ratio, at most {} of each group.\n\n", max_listed_cycles);
        for (const Technology_band& band : m_bands) {
            add_cycles(fmt::format("technology {} - {}", band.first, band.last), get_types(band.first, band.last));
        }
        for (std::size_t i = 1; i < m_bands.size(); ++i) {
            add_cycles(fmt::format("technology up to {}", m_bands[i].last), get_types(0, m_bands[i].last));
        }
        add_cycles("all without ships", get_land_and_air_types());
        std::vector<unit_t> ground = m_matchups.types;
        std::erase_if(ground, [this](const unit_t type) -> bool { return get_type(type).battle_type != Battle_type::bit_ground; });
        add_cycles("ground types only", ground);
    }

    void add_terrain()
    {
        add_heading("What terrain does for the defender");
        add("Over all attackers of land types and aircraft: the chance that the defender is destroyed, and the ratio of the\n");
        add("losses of all attackers to those of the defender.\n\n");
        add("{:<15} {:>9} {:>9} {:>9}   {:>9} {:>9} {:>9}\n", "", "open", "defensive", "city", "open", "defensive", "city");
        const std::vector<unit_t> types = get_land_and_air_types();
        for (const unit_t defender : types) {
            std::array<double, 3> destroyed{};
            std::array<double, 3> ratio    {};
            for (std::size_t i = 0; i < destroyed.size(); ++i) {
                Exchange exchange;
                for (const unit_t attacker : types) {
                    const Matchup& matchup = get_matchup(static_cast<Terrain_class>(i), attacker, defender);
                    destroyed[i]       += matchup.measures[static_cast<std::size_t>(Battle_measure::defender_destroyed)].exact;
                    exchange.destroyed += matchup.attacker_loss.get_total();
                    exchange.lost      += matchup.defender_loss.get_total();
                }
                destroyed[i] /= static_cast<double>(types.size());
                ratio[i]      = get_ratio(exchange);
            }
            add(
                "{:<15} {:>8.1f}% {:>8.1f}% {:>8.1f}%   {:>9.2f} {:>9.2f} {:>9.2f}\n",
                get_type(defender).name, 100.0 * destroyed[0], 100.0 * destroyed[1], 100.0 * destroyed[2], ratio[0], ratio[1], ratio[2]
            );
        }
    }

    void add_cities()
    {
        add_heading("Attacks on a city alone");
        add("The hit points a full city loses in one attack, the chance that it falls, and the production time the attacker\nloses.\n\n{:<15}", "");
        for (const unit_t city : m_matchups.city_types) {
            add(" {:<22}", fmt::format("{} ({} hp)", get_type(city).name, get_type(city).hit_points));
        }
        add("\n");
        for (const unit_t attacker : m_matchups.types) {
            add("{:<15}", get_type(attacker).name);
            for (const unit_t city : m_matchups.city_types) {
                const Matchup& matchup = get_matchup(Terrain_class::city, attacker, city);
                add(
                    " {:>5.1f} {:>7.3f}% {:>5.2f}  ",
                    std::max(0.0, get_type(city).hit_points - matchup.measures[static_cast<std::size_t>(Battle_measure::defender_hit_points)].exact),
                    100.0 * matchup.measures[static_cast<std::size_t>(Battle_measure::defender_destroyed)].exact,
                    matchup.attacker_loss.get_total()
                );
            }
            add("\n");
        }
    }

    void add_shot_table(const char* const title, const std::function<std::string(unit_t shooter, unit_t target)>& get_text)
    {
        add("{}\n\n{:<18}", title, "");
        for (const unit_t type : m_matchups.types) {
            add(" {:>4}", type);
        }
        add("\n");
        for (const unit_t shooter : m_matchups.ranged_types) {
            add("{:>2} {:<15}", shooter, get_type(shooter).name);
            for (const unit_t target : m_matchups.types) {
                add(" {:>4}", get_text(shooter, target));
            }
            add("\n");
        }
        add("\n");
    }

    void add_shots()
    {
        add_heading("Ranged attacks");
        add("All shots of one turn of a new unit on open land, or on open water when it cannot enter that, at a new unit on\n");
        add("open terrain. Nobody strikes back, so the shooter loses nothing; how long it can fire before the enemy comes next\n");
        add("to it is not measured here.\n\n");
        add("{:<15} {:>5} {:>5} {:>6} {:>4} {:>8} {:>6}\n", "", "range", "shots", "turns", "time", "modifier", "vision");
        for (const unit_t type : m_matchups.ranged_types) {
            const Unit_type& t      = get_type(type);
            const int        shots  = std::max(1, get_shots_in_turn(t, Unit_mode::normal));
            const int        turns = t.ranged_attack_ammo / shots;
            add("{:<15} {:>5} {:>5} {:>6} {:>4} {:>8.1f} {:>6}\n", t.name, get_mode_values(t, Unit_mode::normal).range, shots, turns, t.production_time, 0.1 * t.ranged_attack_modifier, get_mode_values(t, Unit_mode::normal).vision_range);
        }
        add("\nTurns: how many the ammunition lasts. Vision: how far the type sees, so that a longer range needs another unit.\n\n");

        const auto get_open = [this](const unit_t shooter, const unit_t target) -> const Matchup& {
            return *m_matchups.find_ranged(get_open_terrain_class(m_tiles, m_matchups.terrains, target), shooter, target);
        };
        const auto get_share = [this, &get_open](const unit_t shooter, const unit_t target) -> double { // of the cost of the shooter
            return get_open(shooter, target).defender_loss.get_total() / static_cast<double>(get_type(shooter).production_time);
        };
        add_shot_table(
            "The chance in percent that the column type is destroyed in one turn; a point: none.",
            [&get_open](const unit_t shooter, const unit_t target) -> std::string {
                const double chance = get_open(shooter, target).measures[static_cast<std::size_t>(Battle_measure::defender_destroyed)].exact;
                return (chance < 0.005) ? "." : fmt::format("{:.0f}", 100.0 * chance);
            }
        );
        add_shot_table(
            "The share in percent of its production time that the shooter destroys in one turn; a point: less than 1.",
            [&get_share](const unit_t shooter, const unit_t target) -> std::string {
                const double share = get_share(shooter, target);
                return (share < 0.01) ? "." : fmt::format("{:.0f}", 100.0 * share);
            }
        );

        add("The best shooter against each type, by that share:\n\n");
        for (const unit_t target : m_matchups.types) {
            const auto is_worse = [&get_share, target](const unit_t lhs, const unit_t rhs) -> bool { return get_share(lhs, target) < get_share(rhs, target); };
            const std::vector<unit_t>::const_iterator best = std::max_element(m_matchups.ranged_types.begin(), m_matchups.ranged_types.end(), is_worse);
            if (best != m_matchups.ranged_types.end()) {
                add("{:<15} {} {:.0f} %\n", get_type(target).name, get_type(*best).name, 100.0 * get_share(*best, target));
            }
        }

        add("\nHit points that a full city loses in one turn of shots:\n\n{:<15}", "");
        for (const unit_t city : m_matchups.city_types) {
            add(" {:>14}", fmt::format("{} ({})", get_type(city).name, get_type(city).hit_points));
        }
        add("\n");
        for (const unit_t shooter : m_matchups.ranged_types) {
            add("{:<15}", get_type(shooter).name);
            for (const unit_t city : m_matchups.city_types) {
                const Matchup& matchup = *m_matchups.find_ranged(Terrain_class::city, shooter, city);
                add(" {:>14.1f}", std::max(0.0, get_type(city).hit_points - matchup.measures[static_cast<std::size_t>(Battle_measure::defender_hit_points)].exact));
            }
            add("\n");
        }
    }

    void add_refusals()
    {
        add_heading("Matchups the rules do not allow");
        add("They were fought anyway and are marked in the JSON file.\n\n");
        for (std::size_t i = 0; i < terrain_class_count; ++i) {
            const Terrain_class terrain_class = static_cast<Terrain_class>(i);
            std::vector<unit_t> no_attack;
            std::vector<unit_t> no_stand;
            for (const unit_t type : m_matchups.types) {
                if (get_matchup(terrain_class, type, m_matchups.types.front()).rule != Command_result::ok) {
                    no_attack.push_back(type);
                }
                if (!get_matchup(terrain_class, m_matchups.types.front(), type).defender_can_stand) {
                    no_stand.push_back(type);
                }
            }
            add("- {}: too few move points to attack into it: {}; cannot stand there: {}\n", c_str(terrain_class), get_names(no_attack), get_names(no_stand));
        }
    }

    const Tiles&                 m_tiles;
    const Matchups&              m_matchups;
    Exchange_table               m_exchanges;
    std::vector<Technology_band> m_bands;
    std::string                  m_text;
};

}

auto make_matchup_summary(const Tiles& tiles, const Matchups& matchups) -> std::string
{
    return Summary{tiles, matchups}.make();
}

} // namespace power_deluxe
