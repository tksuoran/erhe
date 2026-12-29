#include "agent_format.hpp"
#include "battle_terrain.hpp"
#include "game_fixture.hpp"

#include <gtest/gtest.h>

#include <map>
#include <set>
#include <string>

namespace power_deluxe::test {

TEST(Agent_format, a_name_stays_in_its_quotes_and_on_its_line)
{
    EXPECT_EQ(quote_name("Ann"), "\"Ann\"");
    EXPECT_EQ(quote_name("\xc3\x84iti"), "\"\xc3\x84iti\"");
    EXPECT_EQ(quote_name("A\" you\nu1 Infantry"), "\"A? you?u1 Infantry\"");
    EXPECT_EQ(quote_name("a\r\t\x7f\\b"), "\"a????b\"");
    EXPECT_EQ(quote_name("a\xe2\x80\xa8" "b"), "\"a?b\"");     // line separator
    EXPECT_EQ(quote_name("a\xe2\x80\xae" "b"), "\"a?b\"");     // right to left override
    EXPECT_EQ(quote_name("a\xc2\x85" "b"), "\"a?b\"");         // next line
    EXPECT_EQ(quote_name("a\xf3\xa0\x81\x81" "b"), "\"a?b\""); // a tag character, which is not shown
    EXPECT_EQ(quote_name("a\xff\xe2\x80"), "\"a???\"");        // no UTF-8
    EXPECT_EQ(echo_text("move\nu7"), "'move?u7'");
    EXPECT_EQ(echo_text("abcdef", 3), "'abc...'");
}

TEST(Agent_format, directions_and_distances_go_the_short_way)
{
    const Map map = make_map(20, 16, Terrain_default);
    for (const Tile_coordinate from : {Tile_coordinate{0, 0}, Tile_coordinate{1, 0}, Tile_coordinate{19, 15}, Tile_coordinate{10, 7}}) {
        for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
            Tile_coordinate to = from;
            for (int distance = 1; distance <= 5; ++distance) {
                to = map.neighbor(to, direction);
                EXPECT_EQ(get_offset(map, from, to), std::string{get_direction_name(direction)} + std::to_string(distance));
            }
        }
        EXPECT_EQ(get_offset(map, from, from), "0");
    }
    EXPECT_EQ(get_offset(map, {10, 7}, {11, 12}), "S5");
}

TEST(Agent_format, words_are_read_exactly)
{
    EXPECT_EQ(parse_direction("ne"), direction_north_east);
    EXPECT_EQ(parse_direction("NW"), direction_north_west);
    EXPECT_FALSE(parse_direction("E").has_value());
    EXPECT_FALSE(parse_direction("").has_value());
    EXPECT_FALSE(parse_direction("NNE").has_value());
    EXPECT_EQ(parse_unit("u12"), unit_id_t{12});
    for (const char* const text : {"", "u", "12", "u-1", "u1x", "u99999999999"}) {
        EXPECT_FALSE(parse_unit(text).has_value()) << text;
    }
    EXPECT_EQ(parse_hex("12,5"), (Tile_coordinate{12, 5}));
    for (const char* const text : {"", "12", "12,", ",5", "12,5,6", "-1,5", "12, 5", "99999,1"}) {
        EXPECT_FALSE(parse_hex(text).has_value()) << text;
    }
}

TEST(Agent_format, every_type_has_one_word_of_its_own)
{
    const Agent_names     names{get_tiles()};
    std::set<std::string> words;
    for (const unit_t type : collect_battle_types(get_tiles()).units) {
        const std::string& word = names.get_unit_type(type);
        EXPECT_TRUE(words.insert(word).second) << word;
        EXPECT_EQ(word.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_"), std::string::npos) << word;
        unit_t found = Unit_none;
        EXPECT_EQ(names.find_product(get_tiles(), word, found), Type_match::one);
        EXPECT_EQ(found, type);
    }
    unit_t found = Unit_none;
    EXPECT_EQ(names.find_product(get_tiles(), "h. panzer", found), Type_match::one);
    EXPECT_EQ(names.get_unit_type(found), "H_Panzer");
    EXPECT_EQ(names.find_product(get_tiles(), "inf", found), Type_match::one);
    EXPECT_EQ(found, infantry_unit_type);
    EXPECT_EQ(names.find_product(get_tiles(), "heavy", found), Type_match::several);
    EXPECT_EQ(names.find_product(get_tiles(), "No Unit", found), Type_match::none);
    EXPECT_EQ(names.find_product(get_tiles(), "", found), Type_match::none);

    // The same word means the same rules
    std::map<std::string, const Terrain_type*> terrains;
    for (terrain_t terrain = 0; terrain < static_cast<terrain_t>(get_tiles().get_terrain_type_count()); ++terrain) {
        const Terrain_type& type  = get_tiles().get_terrain_type(terrain);
        const Terrain_type& first = *terrains.try_emplace(names.get_terrain_type(terrain), &type).first->second;
        EXPECT_EQ(type.move_cost,            first.move_cost);
        EXPECT_EQ(type.threat,               first.threat);
        EXPECT_EQ(type.defence_bonus,        first.defence_bonus);
        EXPECT_EQ(type.move_type_allow_mask, first.move_type_allow_mask);
    }
}

} // namespace power_deluxe::test
