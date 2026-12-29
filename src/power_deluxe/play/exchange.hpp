#pragma once

#include "battle_oracle.hpp"
#include "types.hpp"

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace power_deluxe {

class Tiles;
struct Unit_type;

// Of the production time of a unit, over the attack of each side; below it for both, the fight says nothing
constexpr double least_loss_share = 0.05;

// The production time destroyed for each one lost, from which a type beats another
constexpr double beats_ratio = 1.1;

// Ratios from here on are as good as no loss and count as equal
constexpr double highest_ratio = 99.0;

class Duel_losses
{
public:
    Production_loss attacker;
    Production_loss defender;
};

// Two attacks: of a type on another one, and of the other on the type (doc/power_deluxe.md "Matchup simulation")
class Exchange
{
public:
    double destroyed  {0.0}; // production time of the other type
    double lost       {0.0}; // production time of the type
    bool   is_harmless{true};
};

[[nodiscard]] auto make_exchange(const Unit_type& type, const Unit_type& other, const Duel_losses& attack, const Duel_losses& reply) -> Exchange;

// Production time destroyed for each one lost, up to highest_ratio
[[nodiscard]] auto get_ratio(const Exchange& exchange) -> double;

enum class Counter_measure : unsigned int {
    ratio = 0,
    production_return
};

// The exchanges of every type with every type, and which type beats which
class Exchange_table
{
public:
    void reset(const Tiles& tiles, std::span<const unit_t> types);
    void set  (unit_t type, unit_t other, const Exchange& exchange);

    [[nodiscard]] auto contains  (unit_t type) const -> bool;
    [[nodiscard]] auto get       (unit_t type, unit_t other) const -> const Exchange&;
    [[nodiscard]] auto get_return(unit_t type, unit_t other) const -> double; // production time won for each one the type costs
    [[nodiscard]] auto is_beaten (unit_t loser, unit_t winner) const -> bool;

    // Of two with the same ratio the one with the higher return is better
    [[nodiscard]] auto get_counter_value(Counter_measure measure, unit_t counter, unit_t type) const -> std::array<double, 2>;

    // Unit_none when nothing beats the type
    [[nodiscard]] auto find_best_counter(Counter_measure measure, unit_t type, std::span<const unit_t> candidates) const -> unit_t;

private:
    [[nodiscard]] auto get_index(unit_t type, unit_t other) const -> std::size_t;

    std::size_t           m_count{0};
    std::vector<int>      m_indices; // for each unit type, -1 when it is not in the table
    std::vector<double>   m_production_times;
    std::vector<Exchange> m_exchanges;
};

class Opponent_result
{
public:
    unit_t type             {0};
    double ratio            {0.0}; // of the winner
    double production_return{0.0};
};

// What a type beats and what beats it, the clearest win first
class Type_report
{
public:
    std::vector<Opponent_result> beats;
    std::vector<Opponent_result> beaten_by;
    unit_t                       best_by_ratio {0}; // Unit_none when nothing beats the type
    unit_t                       best_by_return{0};
};

void make_type_report(const Exchange_table& table, unit_t type, std::span<const unit_t> opponents, Type_report& out_report);

} // namespace power_deluxe
