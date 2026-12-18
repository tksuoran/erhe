#pragma once

#include "types.hpp"

#include <string>
#include <vector>

namespace hextiles {

class Agent_names;
class Player_control;
class Player_view;
class Tiles;
class Unit;

constexpr int sentry_wake_distance = 4; // hexes to an enemy that comes into sight; what the biggest city sees
constexpr int sentry_round_count   = 5; // own rounds that a sentry lasts

// Which units and cities of an agent have an order in this round, and the sentries of an agent, which wake by themselves
// (doc/hextiles.md "Texts for agents"). Humans and bots have no such rules.
class Agent_orders
{
public:
    Agent_orders(const Tiles& tiles, const Agent_names& names, Player_control& control);

    // For a new session, whose Player_control has no orders either
    void clear();

    // For each view that arrives. Wakes sentries and appends a sentence for them.
    void on_view(std::vector<std::string>& out_news);

    void skip      (unit_id_t unit); // not a city that can make something
    void set_sentry(unit_id_t unit); // not a city; ends its goto

    void add_order   (unit_id_t unit); // a command to it was carried out
    void remove_order(unit_id_t unit);

    // The unit can act and the agent has not decided about it in this round, or the city makes nothing and could make something
    [[nodiscard]] auto needs_order(const Unit& unit) const -> bool;

    // A city that makes nothing, or is skipped, is refused while this is true
    [[nodiscard]] auto can_make_something() const -> bool;

private:
    class Sentry
    {
    public:
        unit_id_t              unit       {no_unit_id};
        int                    round_count{0}; // own rounds that have begun since
        int                    hit_points {0};
        std::vector<unit_id_t> near_enemies;   // which do not wake it
    };

    void find_near_enemies(const Player_view& view, const Unit& unit, std::vector<unit_id_t>& out_enemies) const;
    [[nodiscard]] auto update_sentry(const Player_view& view, Sentry& sentry, std::vector<std::string>& out_news) -> bool; // false when it has ended

    const Tiles&           m_tiles;
    const Agent_names&     m_names;
    Player_control&        m_control;
    std::vector<unit_id_t> m_ordered; // in this round
    std::vector<Sentry>    m_sentries;
    std::vector<unit_id_t> m_near_enemies; // scratch
    std::string            m_timed_out;    // scratch: " u7 u9"
    int                    m_turn {0};     // of the last own round
    int                    m_round{0};
};

} // namespace hextiles
