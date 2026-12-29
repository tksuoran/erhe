#pragma once

#include "battle_oracle.hpp"
#include "game_state.hpp"
#include "types.hpp"

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace power_deluxe {

class Tiles;

// The defender attacks the attacker in the same way; everyone stays where it is
[[nodiscard]] auto exchange_sides(const Duel& duel) -> Duel;

// What the rules do not allow; the fight is predicted all the same
class Duel_issues
{
public:
    [[nodiscard]] auto is_possible() const -> bool;

    bool attacker_can_not_stand     {false};
    bool defender_can_not_stand     {false};
    bool attacker_is_city           {false};
    bool attacker_lacks_move_points {false}; // also with all the move points of its type
    bool attacker_has_no_range      {false}; // for a ranged attack
    bool attacker_is_silent_in_city {false}; // the same
    bool attacker_can_not_hide      {false}; // on its terrain, in low mode
    bool defender_can_not_hide      {false};
};

class Duel_checker
{
public:
    explicit Duel_checker(const Tiles& tiles);

    [[nodiscard]] auto check(const Duel& duel) -> Duel_issues;

private:
    const Tiles& m_tiles;
    Game_state   m_state; // two hexes
};

// One sentence for each issue
[[nodiscard]] auto get_issue_texts(const Tiles& tiles, const Duel& duel, const Duel_issues& issues) -> std::vector<std::string>;

// What makes the strikes of one side on the other, one below the other as in a calculation (rules R8, R15 and R16)
enum class Strike_row : unsigned int {
    attack = 0,
    attack_experience,
    light_ground,
    city,
    ranged,
    attack_mode,
    attack_value,
    defense,
    defense_experience,
    terrain,
    defense_mode,
    defense_value,
    hit_chance,
    average_damage
};
constexpr std::size_t strike_row_count = 14;

[[nodiscard]] auto c_str(Strike_row row) -> const char*;

class Strike_entry
{
public:
    std::string value;
    std::string reason;
    bool        is_neutral{false}; // a factor of one, that changes nothing
};

class Strike_explanation
{
public:
    bool                                       can_strike{false};
    std::array<Strike_entry, strike_row_count> entries; // by Strike_row
};

[[nodiscard]] auto explain_strike(
    const Tiles&             tiles,
    const Battle_unit&       striker,
    const Battle_unit&       target,
    terrain_t                target_terrain,
    Attack_kind              kind,
    const Strike_prediction& strike
) -> Strike_explanation;

} // namespace power_deluxe
