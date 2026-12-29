#include "matchup_matrix.hpp"

#include "tiles.hpp"

#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <tuple>

namespace power_deluxe {

namespace {

auto is_shown(const Unit_type& type, const uint32_t battle_types, const int technology_limit) -> bool
{
    return ((battle_types & (1u << type.battle_type)) != 0u) && (type.tech_level <= technology_limit);
}

}

auto c_str(const Matrix_measure measure) -> const char*
{
    switch (measure) {
        case Matrix_measure::defender_destroyed: return "Chance to destroy";
        case Matrix_measure::attacker_destroyed: return "Chance to be destroyed";
        case Matrix_measure::production_won:     return "Production time won";
        case Matrix_measure::production_return:  return "Won per production time";
        default:                                 return "?";
    }
}

auto c_str(const Matrix_order order) -> const char*
{
    switch (order) {
        case Matrix_order::battle_type:     return "Battle type";
        case Matrix_order::technology:      return "Technology";
        case Matrix_order::production_time: return "Production time";
        case Matrix_order::result:          return "Average result";
        default:                            return "?";
    }
}

auto get_value(const Matrix_cell& cell, const Matrix_measure measure) -> double
{
    const double won = cell.defender_loss.get_total() - cell.attacker_loss.get_total();
    switch (measure) {
        case Matrix_measure::defender_destroyed: return cell.defender_destroyed;
        case Matrix_measure::attacker_destroyed: return cell.attacker_destroyed;
        case Matrix_measure::production_won:     return won;
        case Matrix_measure::production_return:  return won / cell.attacker_cost;
        default:                                 return 0.0;
    }
}

auto is_chance(const Matrix_measure measure) -> bool
{
    return (measure == Matrix_measure::defender_destroyed) || (measure == Matrix_measure::attacker_destroyed);
}

auto is_good_for_attacker(const Matrix_measure measure) -> bool
{
    return measure != Matrix_measure::attacker_destroyed;
}

auto get_color_position(const Matrix_measure measure, const double value, const double scale_end) -> double
{
    const double position = std::clamp(value / scale_end, -1.0, 1.0);
    return is_good_for_attacker(measure) ? position : -position;
}

auto Cell_text::get() const -> std::string_view
{
    return std::string_view{characters.data()};
}

auto make_cell_text(const Matrix_measure measure, const double value) -> Cell_text
{
    Cell_text  text;
    const auto set = [&text]<typename... Args>(fmt::format_string<Args...> format, Args&&... args) -> void {
        *fmt::format_to_n(text.characters.data(), text.characters.size() - 1, format, std::forward<Args>(args)...).out = '\0';
    };
    if (is_chance(measure)) {
        const double percent = 100.0 * value;
        if (percent <= 0.0) {
            return text;
        }
        if (percent < 0.5) {
            set("<1");
        } else if ((percent >= 99.5) && (percent < 99.995)) {
            set(">99");
        } else {
            set("{:.0f}", percent);
        }
        return text;
    }
    if (std::abs(value) < 0.05) {
        return text;
    }
    if (std::abs(value) < 9.95) {
        set("{:+.1f}", value);
    } else {
        set("{:+.0f}", value);
    }
    return text;
}

Matchup_matrix::Matchup_matrix(const Tiles& tiles)
    : m_tiles  {tiles}
    , m_oracle {tiles}
    , m_checker{tiles}
{
}

auto Matchup_matrix::read_types() -> bool
{
    m_types = Battle_types{};
    m_cells          .clear();
    m_rows           .clear();
    m_columns        .clear();
    m_row_averages   .clear();
    m_column_averages.clear();
    m_row_indices   .assign(m_tiles.get_unit_type_count(), -1);
    m_column_indices.assign(m_tiles.get_unit_type_count(), -1);
    const std::optional<Battle_terrains> terrains = find_battle_terrains(m_tiles);
    if (!terrains.has_value()) {
        return false;
    }
    m_terrains = terrains.value();
    m_types    = collect_battle_types(m_tiles);
    std::erase_if(
        m_types.cities,
        [this](const unit_t type) -> bool { return !find_city_terrain(m_tiles, m_tiles.get_unit_type(type).city_size).has_value(); }
    );
    if (m_types.units.empty()) {
        return false;
    }
    int    index = 0;
    double sum   = 0.0;
    for (const unit_t type : m_types.units) {
        m_row_indices   [type] = index;
        m_column_indices[type] = index;
        ++index;
        sum += static_cast<double>(m_tiles.get_unit_type(type).production_time);
    }
    for (const unit_t type : m_types.cities) {
        m_column_indices[type] = index++;
    }
    m_average_production_time = sum / static_cast<double>(m_types.units.size());
    m_cells.resize(m_types.units.size() * static_cast<std::size_t>(index));
    return true;
}

auto Matchup_matrix::get_terrain(const Side_setup& side, const unit_t type) const -> terrain_t
{
    if (side.terrain.has_value()) {
        return side.terrain.value();
    }
    const int city_size = m_tiles.get_unit_type(type).city_size;
    if (city_size > 0) {
        return find_city_terrain(m_tiles, city_size).value_or(m_terrains[static_cast<std::size_t>(Terrain_class::city)]);
    }
    return m_terrains[static_cast<std::size_t>(get_open_terrain_class(m_tiles, m_terrains, type))];
}

auto Matchup_matrix::make_unit(const Side_setup& side, const unit_t type) const -> Battle_unit
{
    const int full = m_tiles.get_unit_type(type).hit_points;
    return Battle_unit{.type = type, .experience = side.experience, .hit_points = std::max(1, ((full * side.hit_points_percent) + 50) / 100)};
}

auto Matchup_matrix::make_duel(const Matrix_setup& setup, const unit_t attacker, const unit_t defender) const -> Duel
{
    return Duel{
        .attacker         = make_unit(setup.attacker, attacker),
        .defender         = make_unit(setup.defender, defender),
        .attacker_terrain = get_terrain(setup.attacker, attacker),
        .defender_terrain = get_terrain(setup.defender, defender),
        .kind             = setup.kind,
        .shots            = (setup.kind == Attack_kind::ranged) ? get_shots_in_turn(m_tiles.get_unit_type(attacker), Unit_mode::normal) : 1
    };
}

void Matchup_matrix::compute(const Matrix_setup& setup)
{
    m_kind = setup.kind;
    std::size_t index = 0;
    for (const unit_t attacker : m_types.units) {
        for (const std::vector<unit_t>* const defenders : {&m_types.units, &m_types.cities}) {
            for (const unit_t defender : *defenders) {
                const Duel duel = make_duel(setup, attacker, defender);
                m_oracle.predict(duel, m_prediction);
                const Duel_round_state& result = m_prediction.get_result();
                m_cells[index++] = Matrix_cell{
                    .attacker            = attacker,
                    .defender            = defender,
                    .attacker_destroyed  = result.attacker.destroyed,
                    .defender_destroyed  = result.defender.destroyed,
                    .attacker_hit_points = result.attacker.expected_hit_points,
                    .defender_hit_points = result.defender.expected_hit_points,
                    .attacker_loss       = m_prediction.attacker_loss,
                    .defender_loss       = m_prediction.defender_loss,
                    .attacker_cost       = static_cast<double>(m_tiles.get_unit_type(attacker).production_time),
                    .issues              = m_checker.check(duel)
                };
            }
        }
    }
}

void Matchup_matrix::fill_exchanges(Exchange_table& out_table)
{
    const Matrix_setup new_units;
    const auto         get_losses = [&](const unit_t attacker, const unit_t defender) -> Duel_losses {
        m_oracle.predict(make_duel(new_units, attacker, defender), m_prediction);
        return Duel_losses{.attacker = m_prediction.attacker_loss, .defender = m_prediction.defender_loss};
    };
    const std::vector<unit_t>& types = m_types.units;
    out_table.reset(m_tiles, types);
    for (std::size_t i = 0; i < types.size(); ++i) {
        for (std::size_t j = i; j < types.size(); ++j) {
            const Unit_type&  type   = m_tiles.get_unit_type(types[i]);
            const Unit_type&  other  = m_tiles.get_unit_type(types[j]);
            const Duel_losses attack = get_losses(types[i], types[j]);
            const Duel_losses reply  = get_losses(types[j], types[i]);
            out_table.set(types[i], types[j], make_exchange(type,  other, attack, reply));
            out_table.set(types[j], types[i], make_exchange(other, type,  reply,  attack));
        }
    }
}

auto Matchup_matrix::get_average(const std::span<const unit_t> attackers, const std::span<const unit_t> defenders, const Matrix_measure measure) const -> double
{
    double sum = 0.0;
    for (const unit_t attacker : attackers) {
        for (const unit_t defender : defenders) {
            sum += get_value(get_cell(attacker, defender), measure);
        }
    }
    const std::size_t count = attackers.size() * defenders.size();
    return (count > 0) ? (sum / static_cast<double>(count)) : 0.0;
}

void Matchup_matrix::sort(std::vector<unit_t>& types, std::vector<double>& averages, const Matrix_order order)
{
    m_sort_entries.clear();
    for (std::size_t i = 0; i < types.size(); ++i) {
        const Unit_type& type       = m_tiles.get_unit_type(types[i]);
        const double     battle     = static_cast<double>(type.battle_type);
        const double     technology = static_cast<double>(type.tech_level);
        Sort_entry       entry{.type = types[i], .average = averages[i]};
        switch (order) {
            case Matrix_order::battle_type:     entry.key = {battle, technology}; break;
            case Matrix_order::technology:      entry.key = {technology, battle}; break;
            case Matrix_order::production_time: entry.key = {static_cast<double>(type.production_time), technology}; break;
            case Matrix_order::result:          entry.key = {averages[i]}; break; // arrange() has the sign
            default: break;
        }
        m_sort_entries.push_back(entry);
    }
    std::sort(
        m_sort_entries.begin(),
        m_sort_entries.end(),
        [](const Sort_entry& lhs, const Sort_entry& rhs) -> bool { return std::tie(lhs.key, lhs.type) < std::tie(rhs.key, rhs.type); }
    );
    for (std::size_t i = 0; i < types.size(); ++i) {
        types   [i] = m_sort_entries[i].type;
        averages[i] = m_sort_entries[i].average;
    }
}

void Matchup_matrix::arrange(const Matrix_filter& filter, const Matrix_order order, const Matrix_measure measure)
{
    m_rows   .clear();
    m_columns.clear();
    for (const unit_t type : m_types.units) {
        const Unit_type& unit_type = m_tiles.get_unit_type(type);
        const bool can_attack = (m_kind == Attack_kind::close) || has_ranged_attack(unit_type, Unit_mode::normal);
        if (can_attack && is_shown(unit_type, filter.attacker_battle_types, filter.technology_limit)) {
            m_rows.push_back(type);
        }
        if (is_shown(unit_type, filter.defender_battle_types, filter.technology_limit)) {
            m_columns.push_back(type);
        }
    }
    for (const unit_t type : m_types.cities) {
        if (is_shown(m_tiles.get_unit_type(type), filter.defender_battle_types, filter.technology_limit)) {
            m_columns.push_back(type);
        }
    }

    // The best for the attacker first, so the lowest
    const double sign = is_good_for_attacker(measure) ? -1.0 : 1.0;
    m_row_averages   .clear();
    m_column_averages.clear();
    for (const unit_t& type : m_rows) {
        m_row_averages.push_back(sign * get_average(std::span<const unit_t>{&type, 1}, m_columns, measure));
    }
    for (const unit_t& type : m_columns) {
        m_column_averages.push_back(sign * get_average(m_rows, std::span<const unit_t>{&type, 1}, measure));
    }
    sort(m_rows,    m_row_averages,    order);
    sort(m_columns, m_column_averages, order);
    for (double& average : m_row_averages) {
        average *= sign;
    }
    for (double& average : m_column_averages) {
        average *= sign;
    }
}

auto Matchup_matrix::get_types() const -> const Battle_types&
{
    return m_types;
}

auto Matchup_matrix::get_rows() const -> std::span<const unit_t>
{
    return m_rows;
}

auto Matchup_matrix::get_columns() const -> std::span<const unit_t>
{
    return m_columns;
}

auto Matchup_matrix::contains(const unit_t attacker, const unit_t defender) const -> bool
{
    const auto has = [](const std::vector<int>& indices, const unit_t type) -> bool {
        return (type >= 0) && (static_cast<std::size_t>(type) < indices.size()) && (indices[type] >= 0);
    };
    return has(m_row_indices, attacker) && has(m_column_indices, defender);
}

auto Matchup_matrix::get_cell(const unit_t attacker, const unit_t defender) const -> const Matrix_cell&
{
    ERHE_VERIFY(contains(attacker, defender));
    const std::size_t column_count = m_types.units.size() + m_types.cities.size();
    return m_cells[(static_cast<std::size_t>(m_row_indices[attacker]) * column_count) + static_cast<std::size_t>(m_column_indices[defender])];
}

auto Matchup_matrix::get_last_technology() const -> int
{
    int last = 0;
    for (const unit_t type : m_types.units) {
        last = std::max(last, m_tiles.get_unit_type(type).tech_level);
    }
    return last;
}

auto Matchup_matrix::get_scale_end(const Matrix_measure measure) const -> double
{
    return (measure == Matrix_measure::production_won) ? std::max(1.0, std::round(m_average_production_time)) : 1.0;
}

auto Matchup_matrix::get_row_average(const std::size_t row) const -> double
{
    return m_row_averages[row];
}

auto Matchup_matrix::get_column_average(const std::size_t column) const -> double
{
    return m_column_averages[column];
}

auto list_battle_terrains(const Tiles& tiles) -> std::vector<terrain_t>
{
    const auto get_key = [&tiles](const terrain_t terrain) -> std::tuple<const std::string&, int, int, uint32_t, int> {
        const Terrain_type& type = tiles.get_terrain_type(terrain);
        return {type.name, type.defence_bonus, type.city_size, type.move_type_allow_mask, type.move_cost};
    };
    std::vector<terrain_t> result;
    for (terrain_t terrain = 0; terrain < static_cast<terrain_t>(tiles.get_terrain_type_count()); ++terrain) {
        if ((tiles.get_terrain_type(terrain).move_type_allow_mask == 0u) || tiles.get_terrain_type(terrain).name.empty()) {
            continue; // a placeholder
        }
        const bool is_listed = std::any_of(result.begin(), result.end(), [&](const terrain_t other) -> bool { return get_key(other) == get_key(terrain); });
        if (!is_listed) {
            result.push_back(terrain);
        }
    }
    return result;
}

} // namespace power_deluxe
