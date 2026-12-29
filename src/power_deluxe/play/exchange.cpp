#include "exchange.hpp"

#include "tiles.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>

namespace power_deluxe {

auto make_exchange(const Unit_type& type, const Unit_type& other, const Duel_losses& attack, const Duel_losses& reply) -> Exchange
{
    Exchange exchange;
    exchange.destroyed   = attack.defender.get_total() + reply.attacker.get_total();
    exchange.lost        = attack.attacker.get_total() + reply.defender.get_total();
    exchange.is_harmless =
        (exchange.destroyed < (least_loss_share * other.production_time)) &&
        (exchange.lost      < (least_loss_share * type .production_time));
    return exchange;
}

auto get_ratio(const Exchange& exchange) -> double
{
    if (exchange.lost > 0.0) {
        return std::min(highest_ratio, exchange.destroyed / exchange.lost);
    }
    return (exchange.destroyed > 0.0) ? highest_ratio : 1.0;
}

void Exchange_table::reset(const Tiles& tiles, const std::span<const unit_t> types)
{
    m_count = types.size();
    m_indices.assign(tiles.get_unit_type_count(), -1);
    m_production_times.clear();
    for (const unit_t type : types) {
        m_indices[type] = static_cast<int>(m_production_times.size());
        m_production_times.push_back(static_cast<double>(tiles.get_unit_type(type).production_time));
    }
    m_exchanges.assign(m_count * m_count, Exchange{});
}

auto Exchange_table::contains(const unit_t type) const -> bool
{
    return (type >= 0) && (static_cast<std::size_t>(type) < m_indices.size()) && (m_indices[type] >= 0);
}

auto Exchange_table::get_index(const unit_t type, const unit_t other) const -> std::size_t
{
    ERHE_VERIFY(contains(type) && contains(other));
    return (static_cast<std::size_t>(m_indices[type]) * m_count) + static_cast<std::size_t>(m_indices[other]);
}

void Exchange_table::set(const unit_t type, const unit_t other, const Exchange& exchange)
{
    m_exchanges[get_index(type, other)] = exchange;
}

auto Exchange_table::get(const unit_t type, const unit_t other) const -> const Exchange&
{
    return m_exchanges[get_index(type, other)];
}

auto Exchange_table::get_return(const unit_t type, const unit_t other) const -> double
{
    const Exchange& exchange = get(type, other);
    return (exchange.destroyed - exchange.lost) / m_production_times[m_indices[type]];
}

auto Exchange_table::is_beaten(const unit_t loser, const unit_t winner) const -> bool
{
    const Exchange& exchange = get(winner, loser);
    return !exchange.is_harmless && (get_ratio(exchange) >= beats_ratio);
}

auto Exchange_table::get_counter_value(const Counter_measure measure, const unit_t counter, const unit_t type) const -> std::array<double, 2>
{
    const double gain = get_return(counter, type);
    return (measure == Counter_measure::ratio) ? std::array<double, 2>{get_ratio(get(counter, type)), gain} : std::array<double, 2>{gain, 0.0};
}

auto Exchange_table::find_best_counter(const Counter_measure measure, const unit_t type, const std::span<const unit_t> candidates) const -> unit_t
{
    unit_t                best = Unit_none;
    std::array<double, 2> best_value{};
    for (const unit_t candidate : candidates) {
        if (!is_beaten(type, candidate)) {
            continue;
        }
        const std::array<double, 2> value = get_counter_value(measure, candidate, type);
        if ((best == Unit_none) || (value > best_value)) {
            best       = candidate;
            best_value = value;
        }
    }
    return best;
}

void make_type_report(const Exchange_table& table, const unit_t type, const std::span<const unit_t> opponents, Type_report& out_report)
{
    const auto add = [&table](const unit_t winner, const unit_t loser, const unit_t listed, std::vector<Opponent_result>& out) -> void {
        if (table.is_beaten(loser, winner)) {
            out.push_back(
                Opponent_result{.type = listed, .ratio = get_ratio(table.get(winner, loser)), .production_return = table.get_return(winner, loser)}
            );
        }
    };
    const auto is_clearer = [](const Opponent_result& lhs, const Opponent_result& rhs) -> bool {
        return (lhs.ratio != rhs.ratio) ? (lhs.ratio > rhs.ratio) : (lhs.production_return > rhs.production_return);
    };
    out_report.beats    .clear();
    out_report.beaten_by.clear();
    for (const unit_t opponent : opponents) {
        add(type, opponent, opponent, out_report.beats);
        add(opponent, type, opponent, out_report.beaten_by);
    }
    std::stable_sort(out_report.beats    .begin(), out_report.beats    .end(), is_clearer);
    std::stable_sort(out_report.beaten_by.begin(), out_report.beaten_by.end(), is_clearer);
    out_report.best_by_ratio  = table.find_best_counter(Counter_measure::ratio,             type, opponents);
    out_report.best_by_return = table.find_best_counter(Counter_measure::production_return, type, opponents);
}

} // namespace power_deluxe
