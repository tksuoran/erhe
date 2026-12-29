#include "agent_advice.hpp"
#include "agent_format.hpp"
#include "game_fixture.hpp"

#include <set>
#include <string>

namespace power_deluxe::test {

TEST(Agent_advice, every_refusal_and_every_error_has_a_name_and_an_advice)
{
    ASSERT_STREQ(c_str(static_cast<Command_result>(static_cast<unsigned int>(Command_result::bad_pause_length) + 1)), "?"); // it is the last one
    std::set<std::string> names;
    for (unsigned int i = 0; i <= static_cast<unsigned int>(Command_result::bad_pause_length); ++i) {
        const Command_result result = static_cast<Command_result>(i);
        EXPECT_TRUE(names.insert(get_name(result)).second) << get_name(result);
        EXPECT_GT(std::string{get_advice(result)}.size(), 10u) << get_name(result);
    }
    names.clear();
    for (unsigned int i = 0; i <= static_cast<unsigned int>(Tool_error::not_sent); ++i) {
        const Tool_error error = static_cast<Tool_error>(i);
        EXPECT_TRUE(names.insert(get_name(error)).second) << get_name(error);
        EXPECT_GT(std::string{get_advice(error)}.size(), 10u) << get_name(error);
    }
}

class Refusal_test : public Game_fixture
{
protected:
    [[nodiscard]] auto refuse(const Game_command& command) -> std::string
    {
        const Command_result result = send(0, command);
        EXPECT_NE(result, Command_result::ok);
        return describe_values(get_tiles(), names, state, 0, command, result);
    }

    Agent_names names{get_tiles()};
};

TEST_F(Refusal_test, a_refusal_has_the_values_behind_it)
{
    const Tile_coordinate home = get_city_location(0);
    state.find_unit(infantry[0])->move_points = 10;
    const Move_command step{.unit = infantry[0], .target = state.map.neighbor(home, direction_south)};
    EXPECT_EQ(refuse(step), "u2 has 10 of 30, Plain2 at 0,5 costs 15");
    EXPECT_EQ(
        describe_refusal(get_tiles(), names, state, 0, step, Command_result::not_enough_move_points),
        "not_enough_move_points: u2 has 10 of 30, Plain2 at 0,5 costs 15. It has all of them again next turn; goto continues by itself then."
    );
    EXPECT_EQ(refuse(Move_command{.unit = infantry[0], .target = {3, 4}}), "3,4 is 3 away");
    EXPECT_EQ(refuse(Set_production_command{.city = cities[0], .type = 8}), "H_Panzer needs 45, you have 33");

    state.find_unit(infantry[0])->move_points = 30;
    const unit_id_t other = add(0, infantry_unit_type, state.map.neighbor(home, direction_south));
    EXPECT_EQ(refuse(step), "u" + std::to_string(other) + " Infantry is at 0,5");
    static_cast<void>(add(1, infantry_unit_type, state.map.neighbor(home, direction_north)));
    EXPECT_EQ(refuse(Move_command{.unit = infantry[0], .target = state.map.neighbor(home, direction_north)}), "attacks are allowed from turn 5, this is turn 1");

    constexpr unit_t artillery = 25;
    state.turn = 5;
    const unit_id_t gun = add(0, artillery, {10, 10});
    EXPECT_EQ(refuse(Ranged_attack_command{.unit = gun, .target = {0, 10}}), "0,10 is 10 away, the range of u" + std::to_string(gun) + " is 2 to 8");
    EXPECT_EQ(refuse(Load_command{.carrier = infantry[0], .unit = gun}), "u2 Infantry does not carry u" + std::to_string(gun) + " Artillery");
}

} // namespace power_deluxe::test
