#include "agent_orders.hpp"

#include "agent_format.hpp"
#include "game_rules.hpp"
#include "game_state.hpp"
#include "player_control.hpp"
#include "player_view.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <utility>

namespace hextiles {

namespace {

[[nodiscard]] auto contains(const std::vector<unit_id_t>& units, const unit_id_t unit) -> bool
{
    return std::find(units.begin(), units.end(), unit) != units.end();
}

}

Agent_orders::Agent_orders(const Tiles& tiles, const Agent_names& names, Player_control& control)
    : m_tiles  {tiles}
    , m_names  {names}
    , m_control{control}
{
}

void Agent_orders::clear()
{
    m_ordered .clear();
    m_sentries.clear();
    m_skips   .clear();
    m_round_count = 0;
    m_turn        = 0;
    m_round       = 0;
}

void Agent_orders::on_view(std::vector<std::string>& out_news)
{
    const Player_view& view           = *m_control.get_view();
    const bool         is_own         = view.current_player == view.player;
    const bool         is_round_start = is_own && ((view.turn != m_turn) || (view.round != m_round));
    if (is_round_start) {
        m_turn  = view.turn;
        m_round = view.round;
        ++m_round_count;
        m_ordered.clear();
        std::erase_if(m_skips, [this](const Skip& skip) -> bool { return skip.round < (m_round_count - 1); });
    }
    std::erase_if(m_sentries, [this, &view, &out_news](Sentry& sentry) -> bool { return !update_sentry(view, sentry, out_news); });
}

auto Agent_orders::update_sentry(const Player_view& view, Sentry& sentry, std::vector<std::string>& out_news) -> bool
{
    const Unit* const unit = view.find_own_unit(sentry.unit);
    if ((unit == nullptr) || !m_control.get_orders().is_on_sentry(sentry.unit)) {
        return false; // lost, a city now, or told to do something else
    }
    if (unit->hit_points < sentry.hit_points) {
        out_news.push_back(
            fmt::format("Your {} woke from sentry: it was damaged, hp{}/{}.", to_unit_text(unit->id), unit->hit_points, m_tiles.get_unit_type(unit->type).hit_points)
        );
        m_control.cancel_orders(sentry.unit);
        return false;
    }
    sentry.hit_points = unit->hit_points;

    find_near_enemies(view, *unit, m_near_enemies);
    for (const unit_id_t id : m_near_enemies) {
        if (!contains(sentry.near_enemies, id)) {
            const Enemy_unit& enemy = *view.find_enemy_unit(id);
            out_news.push_back(
                fmt::format(
                    "Your {} woke from sentry: {} {} of {} came to {} {}.", to_unit_text(unit->id), to_unit_text(id), m_names.get_unit_type(enemy.type),
                    to_player_text(enemy.player), to_text(enemy.location), get_offset(view.known_terrain.terrain, unit->location, enemy.location)
                )
            );
            m_control.cancel_orders(sentry.unit);
            return false;
        }
    }
    std::swap(sentry.near_enemies, m_near_enemies);
    return true;
}

void Agent_orders::find_near_enemies(const Player_view& view, const Unit& unit, std::vector<unit_id_t>& out_enemies) const
{
    out_enemies.clear();
    for (const Enemy_unit& enemy : view.enemy_units) {
        if (view.known_terrain.terrain.distance(unit.location, enemy.location) <= sentry_wake_distance) {
            out_enemies.push_back(enemy.id);
        }
    }
}

auto Agent_orders::skip(const unit_id_t unit) -> Skip_result
{
    const Unit_orders& orders          = m_control.get_orders();
    const bool         has_other_order = orders.is_on_sentry(unit) || orders.get_move_to(unit).has_value() || is_city(m_tiles, *m_control.get_view()->find_own_unit(unit));
    const bool         is_second       = std::any_of(
        m_skips.begin(),
        m_skips.end(),
        [this, unit](const Skip& skip) -> bool { return (skip.unit == unit) && (skip.round < m_round_count); }
    );
    if (is_second && !has_other_order) {
        set_sentry(unit);
        return Skip_result::on_sentry;
    }
    m_control.skip_unit(unit);
    add_order(unit);
    if (!has_other_order) {
        m_skips.push_back(Skip{.unit = unit, .round = m_round_count});
    }
    return Skip_result::skipped;
}

void Agent_orders::forget_skip(const unit_id_t unit)
{
    std::erase_if(m_skips, [unit](const Skip& skip) -> bool { return skip.unit == unit; });
}

void Agent_orders::set_sentry(const unit_id_t unit)
{
    m_control.cancel_orders(unit);
    m_control.set_sentry(unit);
    const Player_view& view     = *m_control.get_view();
    const Unit&        own_unit = *view.find_own_unit(unit);
    std::erase_if(m_sentries, [unit](const Sentry& sentry) -> bool { return sentry.unit == unit; });
    Sentry& sentry = m_sentries.emplace_back();
    sentry.unit       = unit;
    sentry.hit_points = own_unit.hit_points;
    find_near_enemies(view, own_unit, sentry.near_enemies);
    add_order(unit);
}

void Agent_orders::add_order(const unit_id_t unit)
{
    forget_skip(unit);
    if (!contains(m_ordered, unit)) {
        m_ordered.push_back(unit);
    }
}

void Agent_orders::remove_order(const unit_id_t unit)
{
    forget_skip(unit);
    std::erase(m_ordered, unit);
}

// Of the orders themselves: a sentry that got another order leaves m_sentries with the next view only
auto Agent_orders::get_sentry_count() const -> int
{
    const Unit_orders& orders = m_control.get_orders();
    return static_cast<int>(std::count_if(m_sentries.begin(), m_sentries.end(), [&orders](const Sentry& sentry) -> bool { return orders.is_on_sentry(sentry.unit); }));
}

auto Agent_orders::can_make_something(const Unit& city) const -> bool
{
    const Game_state& state = m_control.get_known_state();
    const int technology = get_usable_technology(m_control.get_view()->technology, m_control.get_known_state().parameters.technology_factor);
    for (unit_t type = 0; type < static_cast<unit_t>(m_tiles.get_unit_type_count()); ++type) {
        const Unit_type& product = m_tiles.get_unit_type(type);
        if (can_be_produced_at(m_tiles, state.map, state.parameters.production_rule, product, city.location) && (product.tech_level <= technology)) {
            return true;
        }
    }
    return false;
}

auto Agent_orders::needs_order(const Unit& unit) const -> bool
{
    return is_city(m_tiles, unit)
        ? ((unit.production == Unit_none) && can_make_something(unit))
        : (!contains(m_ordered, unit.id) && m_control.get_orders().is_waiting(unit.id));
}

} // namespace hextiles
