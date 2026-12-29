#include "oracle_explorer.hpp"

#include "definition_hash.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <utility>

namespace power_deluxe {

Oracle_explorer::Oracle_explorer(const Tiles& tiles)
    : m_tiles  {tiles}
    , m_oracle {tiles}
    , m_checker{tiles}
    , m_matrix {tiles}
{
}

void Oracle_explorer::update_definitions()
{
    const uint64_t definition_hash = get_definition_hash(m_tiles);
    if (m_has_definitions && (definition_hash == m_definition_hash)) {
        return;
    }
    m_has_definitions = true;
    m_definition_hash = definition_hash;
    m_is_ready        = m_matrix.read_types();
    m_terrains        = list_battle_terrains(m_tiles);
    m_shown_cells.clear();
    if (!is_battle_type(m_selected_type)) {
        m_selected_type = Unit_none;
    }
    if (!m_is_ready || !is_battle_type(m_attack.duel.attacker.type) || !is_battle_type(m_attack.duel.defender.type)) {
        m_has_pair = false;
    }
    if (!m_is_ready) {
        return;
    }
    compute_matrix();
    m_matrix.fill_exchanges(m_exchanges);
    make_type_report();
    if (m_has_pair) {
        Duel duel = m_attack.duel;
        duel.attacker.hit_points = std::min(duel.attacker.hit_points, m_tiles.get_unit_type(duel.attacker.type).hit_points);
        duel.defender.hit_points = std::min(duel.defender.hit_points, m_tiles.get_unit_type(duel.defender.type).hit_points);
        open_pair(duel);
    }
}

auto Oracle_explorer::is_ready() const -> bool
{
    return m_is_ready;
}

auto Oracle_explorer::is_battle_type(const unit_t type) const -> bool
{
    const Battle_types& types = m_matrix.get_types();
    return
        (std::find(types.units .begin(), types.units .end(), type) != types.units .end()) ||
        (std::find(types.cities.begin(), types.cities.end(), type) != types.cities.end());
}

void Oracle_explorer::compute_matrix()
{
    m_matrix.compute(m_setup);
    arrange_matrix();
}

void Oracle_explorer::arrange_matrix()
{
    m_matrix.arrange(m_filter, m_order, m_measure);
    const double scale_end = m_matrix.get_scale_end(m_measure);
    m_shown_cells.clear();
    for (const unit_t attacker : m_matrix.get_rows()) {
        for (const unit_t defender : m_matrix.get_columns()) {
            const Matrix_cell& cell  = m_matrix.get_cell(attacker, defender);
            const double       value = get_value(cell, m_measure);
            m_shown_cells.push_back(
                Shown_cell{
                    .attacker       = attacker,
                    .defender       = defender,
                    .color_position = get_color_position(m_measure, value, scale_end),
                    .text           = make_cell_text(m_measure, value),
                    .is_possible    = cell.issues.is_possible()
                }
            );
        }
    }
}

void Oracle_explorer::set_setup(const Matrix_setup& setup)
{
    m_setup = setup;
    compute_matrix();
    if (m_has_pair) {
        open_pair(m_attack.duel.attacker.type, m_attack.duel.defender.type);
    }
}

void Oracle_explorer::set_kind(const Attack_kind kind)
{
    m_setup.kind = kind;
    compute_matrix();
    if (m_has_pair) {
        Duel duel = m_attack.duel;
        duel.kind = kind;
        open_pair(duel);
    }
}

void Oracle_explorer::set_filter(const Matrix_filter& filter)
{
    m_filter = filter;
    arrange_matrix();
    make_type_report();
}

void Oracle_explorer::set_order(const Matrix_order order)
{
    m_order = order;
    arrange_matrix();
}

void Oracle_explorer::set_measure(const Matrix_measure measure)
{
    m_measure = measure;
    arrange_matrix();
}

void Oracle_explorer::exchange_sides()
{
    std::swap(m_setup .attacker,              m_setup .defender);
    std::swap(m_filter.attacker_battle_types, m_filter.defender_battle_types);
    m_filter.attacker_battle_types &= Matrix_filter::unit_bits; // a city does not attack
    if (m_filter.attacker_battle_types == 0u) {
        m_filter.attacker_battle_types = Matrix_filter::unit_bits;
    }
    compute_matrix();
    if (m_has_pair) {
        open_pair(power_deluxe::exchange_sides(m_attack.duel));
    }
}

void Oracle_explorer::reset_to_new_units()
{
    m_setup.attacker = Side_setup{.terrain = m_setup.attacker.terrain};
    m_setup.defender = Side_setup{.terrain = m_setup.defender.terrain};
    compute_matrix();
    if (m_has_pair) {
        Duel duel = m_attack.duel;
        duel.attacker = make_new_battle_unit(m_tiles, duel.attacker.type);
        duel.defender = make_new_battle_unit(m_tiles, duel.defender.type);
        open_pair(duel);
    }
}

void Oracle_explorer::predict(const Duel& duel, Pair_attack& out_attack)
{
    out_attack.duel = duel;
    if (duel.kind == Attack_kind::ranged) {
        out_attack.duel.shots = get_shots_in_turn(m_tiles.get_unit_type(duel.attacker.type), duel.attacker.mode);
    }
    m_oracle.predict(out_attack.duel, out_attack.prediction);
    out_attack.issues      = m_checker.check(duel);
    out_attack.issue_texts = get_issue_texts(m_tiles, duel, out_attack.issues);
}

void Oracle_explorer::open_pair(const unit_t attacker, const unit_t defender)
{
    open_pair(m_matrix.make_duel(m_setup, attacker, defender));
}

void Oracle_explorer::open_pair(const Duel& duel)
{
    const Duel pair = duel; // can be the one that is replaced
    if (pair.kind != m_setup.kind) {
        m_setup.kind = pair.kind;
        compute_matrix();
    }
    m_has_pair = true;
    predict(pair,                           m_attack);
    predict(power_deluxe::exchange_sides(pair), m_counter_attack);
    m_attacker_strike = explain_strike(m_tiles, pair.attacker, pair.defender, pair.defender_terrain, pair.kind, m_attack        .prediction.attacker_strike);
    m_defender_strike = explain_strike(m_tiles, pair.defender, pair.attacker, pair.attacker_terrain, pair.kind, m_counter_attack.prediction.attacker_strike);
}

void Oracle_explorer::select_type(const unit_t type)
{
    m_selected_type = type;
    make_type_report();
}

void Oracle_explorer::make_type_report()
{
    m_opponents.clear();
    for (const unit_t type : m_matrix.get_types().units) {
        if (m_tiles.get_unit_type(type).tech_level <= m_filter.technology_limit) {
            m_opponents.push_back(type);
        }
    }
    if (m_exchanges.contains(m_selected_type)) {
        power_deluxe::make_type_report(m_exchanges, m_selected_type, m_opponents, m_type_report);
    } else {
        m_type_report = Type_report{};
    }
}

auto Oracle_explorer::get_setup() const -> const Matrix_setup&
{
    return m_setup;
}

auto Oracle_explorer::get_filter() const -> const Matrix_filter&
{
    return m_filter;
}

auto Oracle_explorer::get_order() const -> Matrix_order
{
    return m_order;
}

auto Oracle_explorer::get_measure() const -> Matrix_measure
{
    return m_measure;
}

auto Oracle_explorer::get_matrix() const -> const Matchup_matrix&
{
    return m_matrix;
}

auto Oracle_explorer::get_shown_cells() const -> std::span<const Shown_cell>
{
    return m_shown_cells;
}

auto Oracle_explorer::get_terrains() const -> std::span<const terrain_t>
{
    return m_terrains;
}

auto Oracle_explorer::has_pair() const -> bool
{
    return m_has_pair;
}

auto Oracle_explorer::get_attack() const -> const Pair_attack&
{
    return m_attack;
}

auto Oracle_explorer::get_counter_attack() const -> const Pair_attack&
{
    return m_counter_attack;
}

auto Oracle_explorer::get_attacker_strike() const -> const Strike_explanation&
{
    return m_attacker_strike;
}

auto Oracle_explorer::get_defender_strike() const -> const Strike_explanation&
{
    return m_defender_strike;
}

auto Oracle_explorer::get_selected_type() const -> unit_t
{
    return m_selected_type;
}

auto Oracle_explorer::get_type_report() const -> const Type_report&
{
    return m_type_report;
}

} // namespace power_deluxe
