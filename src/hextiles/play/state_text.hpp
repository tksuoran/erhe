#pragma once

#include "coordinate.hpp"
#include "types.hpp"
#include "unit_orders.hpp"

#include <cstddef>
#include <deque>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace hextiles {

class Agent_names;
class Agent_orders;
class Player_control;
class Player_view;
class Session;
class Tiles;

enum class State_detail : unsigned int {
    changes = 0, // since the last text; the first text is always full
    full
};

// The most rows of one text; the rest follows in the next one
constexpr std::size_t max_city_rows  = 40;
constexpr std::size_t max_unit_rows  = 80;
constexpr std::size_t max_enemy_rows = 40;
constexpr std::size_t max_site_rows  = 20;
constexpr std::size_t max_news_rows  = 40;

// The text tells the unit limit from this many units and cities on
constexpr int near_unit_limit = max_unit_count - 24;

// City terrain where the player has no city, as it was when last seen
class City_site
{
public:
    static constexpr int unknown_owner = -2; // nobody is no_player

    Tile_coordinate location;
    int             owner{unknown_owner};
};

// Keeps what is known of cities out of sight
class City_sites
{
public:
    void clear ();
    void update(const Tiles& tiles, const Player_view& view); // for each view that arrives

    [[nodiscard]] auto get_sites() const -> const std::vector<City_site>&;

private:
    std::map<Tile_coordinate, int> m_owners;
    std::vector<City_site>         m_sites;
};

// The text of get_state and what has changed since the last one that the agent got (doc/hextiles.md "Texts for agents")
class State_text
{
public:
    State_text(const Tiles& tiles, const Agent_names& names);

    // For a new session: the agent has got nothing yet
    void clear();

    // For each view that arrives, with the events as news
    void on_view         (const Player_view& view);
    void on_orders_ended (const Player_view& view, std::span<const Order_end> ends);
    void add_news        (std::string sentence);

    // The agent gets the text: the next one has only what is different from it
    [[nodiscard]] auto make(const Player_control& control, const Agent_orders& agent_orders, const Session& session, State_detail detail) -> std::string;

    // Whose turn it is and what can be done in it
    [[nodiscard]] auto make_status(const Player_control& control, const Agent_orders& agent_orders, const Session& session) const -> std::string;

    [[nodiscard]] auto get_sites() const -> const std::vector<City_site>&;

private:
    // A line about one thing
    class Row
    {
    public:
        std::string key;        // the first word
        std::string text;
        std::string round_text; // what every round makes full again
        std::string remark;     // not compared
    };

    class Given_row
    {
    public:
        std::string text;
        std::string round_text;
    };

    class Section
    {
    public:
        const char*                      full_title;
        const char*                      change_title;
        const char*                      gone_title;
        std::size_t                      max_rows;
        std::map<std::string, Given_row> given;
        std::vector<Row>                 rows; // now, the most important first
    };

    void collect_players(const Player_view& view, const Session& session);
    void collect_cities (const Player_control& control, const Player_view& view);
    void collect_units  (const Player_control& control, const Agent_orders& agent_orders, const Player_view& view);
    void collect_enemies(const Player_control& control, const Player_view& view);
    void collect_sites  (const Player_view& view);

    enum class Round_news : unsigned int {
        none = 0,
        own_round_began // the agent can tell from the status that its units have all points and shots
    };

    void write_section(Section& section, State_detail detail, Round_news round_news, std::string& out_text) const;
    void add_near_news   (Tile_coordinate target, const std::string& unit);
    void write_news      (std::string& out_text);
    void write_unit_limit(const Player_view& view, State_detail detail, std::string& out_text); // near the limit, when it has changed

    const Tiles&            m_tiles;
    const Agent_names&      m_names;
    City_sites              m_sites;
    std::deque<std::string> m_news;
    std::size_t             m_dropped_news_count{0};
    bool                    m_is_first{true};
    std::string             m_given_unit_limit; // empty when the agent need not think of it

    Section m_players;
    Section m_cities;
    Section m_units;
    Section m_enemies;
    Section m_open_sites;

    // Own rounds that have begun, to know whether one has since the last text
    int m_round_count      {0};
    int m_given_round_count{0};
    int m_turn             {0}; // of the last own round
    int m_round            {0};
};

} // namespace hextiles
