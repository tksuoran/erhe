#include "definition_hash.hpp"
#include "definitions.hpp"
#include "game_fixture.hpp"

#include "erhe_file/damaged_file.hpp"
#include "erhe_file/file.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <functional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace power_deluxe::test {

namespace {

using json = nlohmann::json;

constexpr std::size_t terrain_types     = 0; // places in get_definition_texts()
constexpr std::size_t terrain_groups    = 1;
constexpr std::size_t replacement_rules = 2;
constexpr std::size_t unit_types        = 3;

class Broken_case
{
public:
    std::size_t                file{0};
    std::function<void(json&)> change; // of the list in the file
    std::string                reason; // a part of it
};

[[nodiscard]] auto get_list_name(const std::size_t file) -> const char*
{
    constexpr const char* names[] = {"terrain_types", "terrain_groups", "terrain_replacement_rules", "unit_types"};
    return names[file];
}

[[nodiscard]] auto change_file(const std::size_t file, const std::function<void(json&)>& change) -> std::vector<Definition_text>
{
    std::vector<Definition_text> texts = get_tiles().get_definition_texts();
    json                         root  = json::parse(texts[file].text);
    change(root[get_list_name(file)]);
    texts[file].text = root.dump();
    return texts;
}

[[nodiscard]] auto set_unit(const std::size_t index, const char* const key, json value) -> std::function<void(json&)>
{
    return [index, key, value = std::move(value)](json& list) -> void { list[index][key] = value; };
}

void expect_refused(const std::vector<Definition_text>& texts, const std::string& reason)
{
    std::string error;
    EXPECT_EQ(make_tiles(texts, error), nullptr) << reason;
    EXPECT_NE(error.find(reason), std::string::npos) << error << " instead of " << reason;
}

}

TEST(Definitions, texts_give_the_same_definitions_again)
{
    const std::vector<Definition_text> texts = get_tiles().get_definition_texts();
    ASSERT_EQ(texts.size(), definition_file_count);
    std::string                        error;
    const std::shared_ptr<const Tiles> tiles = make_tiles(texts, error);
    ASSERT_NE(tiles, nullptr) << error;
    EXPECT_TRUE(error.empty());
    EXPECT_EQ(get_definition_hash(*tiles), get_definition_hash(get_tiles()));
    EXPECT_EQ(tiles->get_definition_texts(), texts);
}

// What the editors do without saving is in the texts of a new game, and no later change is
TEST(Definitions, a_new_game_gets_a_copy_of_what_the_editors_have)
{
    Tiles tiles = get_tiles();
    tiles.get_unit_type(infantry_unit_type).fuel = 77;
    tiles.get_terrain_type(Terrain_default).generate_ratio = 0.1f;
    tiles.get_terrain_group(0).base_terrain_type = 21; // the terrain types learn it when the groups are read
    std::string                        error;
    const std::shared_ptr<const Tiles> copy = copy_for_game(tiles, error);
    ASSERT_NE(copy, nullptr) << error;
    const uint64_t hash = get_definition_hash(*copy);
    EXPECT_NE(hash, get_definition_hash(get_tiles()));
    tiles.get_unit_type(infantry_unit_type).fuel = 78;
    EXPECT_EQ(copy->get_unit_type(infantry_unit_type).fuel, 77);
    EXPECT_EQ(copy->get_terrain_type(21).group, 0);
    EXPECT_EQ(copy->get_terrain_type(20).group, -1);
    const std::shared_ptr<const Tiles> again = make_tiles(copy->get_definition_texts(), error);
    ASSERT_NE(again, nullptr) << error;
    EXPECT_EQ(get_definition_hash(*again), hash);

    tiles.get_unit_type(infantry_unit_type).hit_points = 0;
    EXPECT_EQ(copy_for_game(tiles, error), nullptr);
    EXPECT_NE(error.find("unit type 2 (Infantry): hitpoints is 0, and it can be 1 to 250"), std::string::npos) << error;
}

TEST(Definitions, a_list_of_files_that_is_not_complete_is_refused)
{
    const std::vector<Definition_text> texts = get_tiles().get_definition_texts();
    for (std::size_t file = 0; file < definition_file_count; ++file) {
        std::vector<Definition_text> changed = texts;
        changed.erase(changed.begin() + static_cast<std::ptrdiff_t>(file));
        expect_refused(changed, texts[file].name + " is missing");
        changed.push_back(texts[(file + 1) % definition_file_count]);
        expect_refused(changed, "is there twice");
        changed = texts;
        for (const char* const text : {"", "7", "[]", "{", "{}", "\xff", "{\"unit_types\":7}", "{\"unit_types\":[7]}"}) {
            changed[file].text = text;
            expect_refused(changed, texts[file].name);
        }
        changed[file].text = std::string(200'000, '[');
        expect_refused(changed, texts[file].name);
        changed[file].text = std::string(max_definition_text_size, ' ');
        expect_refused(changed, "the limit is");
    }
    std::vector<Definition_text> other = texts;
    other[unit_types].name = "unit_types_v1.json";
    expect_refused(other, "does not read the file unit_types_v1.json");
    other[unit_types].name = "a\nb";
    expect_refused(other, "cannot be shown");
    expect_refused({}, "is missing");
}

TEST(Definitions, every_value_that_a_game_can_not_take_is_refused_with_its_name)
{
    const std::vector<Broken_case> cases{
        // Types and ranges of the numbers
        {unit_types, [](json& list) -> void { list[3].erase("fuel"); },                  "unit type 3: fuel is missing"},
        {unit_types, set_unit(3, "fuel", "much"),                                        "fuel is no integer"},
        {unit_types, set_unit(3, "fuel", 1.5),                                           "fuel is no integer"},
        {unit_types, set_unit(3, "fuel", 4294967296),                                    "fuel is no integer"},
        {unit_types, set_unit(3, "fuel", 18446744073709551615u),                         "fuel is no integer"},
        {unit_types, set_unit(3, "flags", -1),                                           "flags is no integer"},
        {unit_types, set_unit(3, "name", 7),                                             "name is no text"},
        {unit_types, set_unit(3, "name", "a\nb"),                                        "unit type 3: name"},
        {unit_types, set_unit(3, "name", std::string(33, 'x')),                          "unit type 3: name"},
        {unit_types, set_unit(3, "attack", json::array({1, 2, 3})),                      "attack has not 4 values"},
        {unit_types, set_unit(3, "attack", json::array({1, 2, 3, "x"})),                 "attack is no integer"},
        // Divisors, shifts, indices, sizes and bounds of loops
        {unit_types, set_unit(3, "hitpoints", 0),                                        "unit type 3 (Parachute): hitpoints is 0"},
        {unit_types, set_unit(3, "hitpoints", 2000000000),                               "hitpoints is 2000000000"},
        {unit_types, set_unit(32, "hitpoints", 0),                                       "hitpoints is 0"}, // a city
        {unit_types, set_unit(3, "production_time", -1),                                 "production_time is -1"},
        {unit_types, set_unit(3, "production_time", 2000000000),                         "production_time is"},
        {unit_types, set_unit(3, "battle_type", 5),                                      "battle_type is 5"},
        {unit_types, set_unit(3, "battle_type", 4000000000u),                            "battle_type is 4000000000"},
        {unit_types, set_unit(3, "move_type_bits", 256),                                 "move_type_bits is 256"},
        {unit_types, set_unit(3, "cargo_types", 4096),                                   "cargo_types is 4096"},
        {unit_types, set_unit(3, "flags", 2048),                                         "flags is 2048"},
        {unit_types, set_unit(3, "stealth_version", 56),                                 "stealth_version is 56"},
        {unit_types, set_unit(3, "stealth_version", -1),                                 "stealth_version is -1"},
        {unit_types, set_unit(3, "vision_range", json::array({4, 100000})),              "vision_range is 100000"},
        {unit_types, set_unit(3, "visible_from", json::array({-1, 0})),                  "visible_from is -1"},
        {unit_types, set_unit(3, "range", json::array({100000, 0})),                     "range is 100000"},
        {unit_types, set_unit(3, "moves", json::array({-5, 0})),                         "moves is -5"},
        {unit_types, set_unit(3, "ranged_attack_count_per_turn", 100000),                "ranged_attack_count_per_turn is"},
        {unit_types, set_unit(21, "cargo_load_count_per_turn", 0),                       "unit type 21 (Transport): cargo_load_count_per_turn is 0"},
        {unit_types, set_unit(3, "city_size", 5),                                        "city_size is 5"},
        {unit_types, set_unit(3, "attack", json::array({1001, 0, 0, 0})),                "attack is 1001"},
        {unit_types, set_unit(7, "city_attack_modifier", 1000000),                       "attack with its modifiers"},
        {unit_types, set_unit(7, "city_light_ground_modifier", -2147483647),             "attack with its modifiers"},
        {unit_types, set_unit(7, "stealth_defense", 2147483647),                         "defense with its modifiers"},
        {unit_types, set_unit(3, "Sfx", -1),                                             "Sfx is -1"},
        {unit_types, set_unit(3, "Frequ", 2147483647),                                   "Frequ is"},
        // Counts, and what a game needs
        {unit_types, [](json& list) -> void { list.push_back(list[3]); },                "57 unit types"},
        {unit_types, [](json& list) -> void { list = json::array(); },                   "0 unit types"},
        {unit_types, [](json& list) -> void { list[35]["city_size"] = 2; },              "no unit type is a city of size 1"},
        {unit_types, set_unit(1, "city_size", 1),                                        "the start unit that each player begins with is a city"},
        {unit_types, set_unit(1, "flags", 1006),                                         "0 unit types are the start unit"},
        {unit_types, set_unit(3, "flags", 1024),                                         "2 unit types are the start unit"},
        {terrain_types, [](json& list) -> void { list.push_back(list[3]); },             "57 terrain types"},
        {terrain_types, [](json& list) -> void { list.erase(39); list.erase(list.begin() + 38, list.end()); }, "38 terrain types"},
        {terrain_types, [](json& list) -> void { for (json& type : list) { type["city_size"] = 0; } }, "no terrain type is a place for a city"},
        {terrain_types, set_unit(31, "damaged_version", 56),                             "terrain type 31 (Plain): damaged_version is 56"},
        {terrain_types, set_unit(31, "damaged_version", -1),                             "damaged_version is -1"},
        {terrain_types, set_unit(31, "generate_base", 99),                               "generate_base is 99"},
        {terrain_types, set_unit(31, "move_cost", 0),                                    "move_cost is 0"},
        {terrain_types, set_unit(31, "move_cost", -10),                                  "move_cost is -10"},
        {terrain_types, set_unit(31, "threat", 2147483647),                              "threat is"},
        {terrain_types, set_unit(31, "strength", -4),                                    "strength is -4"},
        {terrain_types, set_unit(31, "defence_bonus", 101),                              "defence_bonus is 101"},
        {terrain_types, set_unit(31, "flags", 256),                                      "flags is 256"},
        {terrain_types, set_unit(31, "city_size", 99),                                   "city_size is 99"},
        {terrain_types, set_unit(31, "generate_ratio", 1e300),                           "generate_ratio is no number"},
        {terrain_types, set_unit(31, "generate_ratio", "x"),                             "generate_ratio is no number"},
        {terrain_groups, set_unit(2, "shape_group", 7),                                  "terrain group 2: shape_group is 7"},
        {terrain_groups, set_unit(2, "base_terrain_type", 56),                           "base_terrain_type is 56"},
        {terrain_groups, set_unit(2, "base_terrain_type", -1),                           "base_terrain_type is -1"},
        {terrain_groups, set_unit(2, "base_terrain_type", 20),                           "base_terrain_type is that of group 0 too"},
        {terrain_groups, set_unit(2, "link_first", json::array({0, 0, 56})),             "link_first is 56"},
        {terrain_groups, set_unit(2, "link_group", json::array({7, -1, -1})),            "link_group is 7"},
        {terrain_groups, set_unit(2, "promoted", 7),                                     "promoted is 7"},
        {terrain_groups, set_unit(2, "demoted", -2),                                     "demoted is -2"},
        {terrain_groups, [](json& list) -> void { list.erase(6); },                      "link_group is 6"}, // group 4 links to it
        {terrain_groups, [](json& list) -> void { list.push_back(list[0]); },            "8 terrain groups"},
        {replacement_rules, set_unit(1, "primary", 56),                                  "terrain replacement rule 1: primary is 56"},
        {replacement_rules, set_unit(1, "replacement", -1),                              "replacement is -1"},
        {replacement_rules, set_unit(1, "secondary", json::array({1, 56})),              "secondary is 56"},
        {replacement_rules, set_unit(1, "secondary", json::array({1, 1, 1, 1, 1, 1, 1, 1, 1})), "secondary has not 0 to 8 values"},
        {replacement_rules, set_unit(1, "equal", 1),                                     "equal is not true or false"},
        {replacement_rules, [](json& list) -> void { for (int i = 0; i < 300; ++i) { list.push_back(list[0]); } }, "311 terrain replacement rules"}
    };
    for (const Broken_case& broken : cases) {
        const std::vector<Definition_text> texts = change_file(broken.file, broken.change);
        expect_refused(texts, broken.reason);
        expect_refused(texts, texts[broken.file].name);
    }
}

// A change of any number to a value near its limits is refused or makes definitions that give their hash
TEST(Definitions, texts_that_are_taken_give_their_hash_again)
{
    int taken_count = 0;
    for (const std::size_t file : {terrain_types, terrain_groups, unit_types}) {
        for (const int value : {-1, 0, 1, 50, 250}) {
            const json first = json::parse(get_tiles().get_definition_texts()[file].text)[get_list_name(file)][2];
            for (const auto& [key, old_value] : first.items()) {
                if (!old_value.is_number()) {
                    continue;
                }
                const std::string                  name  = key;
                std::string                        error;
                const std::shared_ptr<const Tiles> tiles = make_tiles(change_file(file, [&name, value](json& list) -> void { list[2][name] = value; }), error);
                EXPECT_EQ(tiles == nullptr, !error.empty());
                if (tiles) {
                    ++taken_count;
                    const std::shared_ptr<const Tiles> again = make_tiles(tiles->get_definition_texts(), error);
                    ASSERT_NE(again, nullptr) << error;
                    EXPECT_EQ(get_definition_hash(*again), get_definition_hash(*tiles)) << name;
                }
            }
        }
    }
    EXPECT_GT(taken_count, 100);
}

// The files of the program itself
class Own_definitions : public testing::Test
{
protected:
    void SetUp() override
    {
        directory = std::filesystem::path{testing::TempDir()} / "power_deluxe_own_definitions";
        std::filesystem::remove_all(directory);
        std::filesystem::create_directories(directory);
        dismiss_notices();
    }
    void TearDown() override { std::filesystem::remove_all(directory); }

    static void dismiss_notices()
    {
        std::string notice;
        while (erhe::file::get_file_notice(notice)) {
            erhe::file::dismiss_file_notice();
        }
    }

    void write(const std::vector<Definition_text>& texts)
    {
        for (const Definition_text& text : texts) {
            ASSERT_TRUE(erhe::file::write_file_via_temp(directory / text.name, text.text));
        }
    }

    [[nodiscard]] auto find_error() const -> std::string
    {
        try {
            const Tiles tiles{directory};
        } catch (const std::runtime_error& e) {
            return e.what();
        }
        return {};
    }

    std::filesystem::path directory;
};

TEST_F(Own_definitions, a_reference_to_a_terrain_that_does_not_exist_is_refused)
{
    ASSERT_NO_FATAL_FAILURE(write(get_tiles().get_definition_texts()));
    EXPECT_EQ(find_error(), "");
    ASSERT_NO_FATAL_FAILURE(write(change_file(terrain_groups, [](json& list) -> void { list[0]["base_terrain_type"] = 60000; })));
    EXPECT_NE(find_error().find("terrain_groups_v1.json"), std::string::npos) << find_error();

    // Fewer types than the groups name
    ASSERT_NO_FATAL_FAILURE(write(change_file(terrain_types, [](json& list) -> void { list.erase(list.begin() + 45, list.end()); })));
    EXPECT_NE(find_error().find("terrain"), std::string::npos) << find_error();
}

TEST_F(Own_definitions, a_value_that_no_game_takes_is_told_and_can_be_repaired)
{
    ASSERT_NO_FATAL_FAILURE(write(change_file(unit_types, [](json& list) -> void { list[2]["battle_type"] = 77; })));
    EXPECT_EQ(find_error(), "");
    std::string notice;
    ASSERT_TRUE(erhe::file::get_file_notice(notice));
    EXPECT_NE(notice.find("battle_type is 77"), std::string::npos) << notice;
}

TEST_F(Own_definitions, a_reload_that_fails_keeps_the_types)
{
    ASSERT_NO_FATAL_FAILURE(write(get_tiles().get_definition_texts()));
    Tiles tiles{directory};
    ASSERT_NO_FATAL_FAILURE(write(change_file(terrain_groups, [](json& list) -> void { list[0]["base_terrain_type"] = 60000; })));
    tiles.load_terrain_group_defs();
    EXPECT_EQ(get_definition_hash(tiles), get_definition_hash(get_tiles()));
    std::string notice;
    EXPECT_TRUE(erhe::file::get_file_notice(notice));
}

// Every index that the editors and the map generator read
TEST_F(Own_definitions, an_index_that_would_be_read_out_of_range_is_refused)
{
    const std::vector<std::tuple<std::size_t, const char*, json>> cases{
        {terrain_types,     "damaged_version",   56},
        {terrain_types,     "generate_base",     -1},
        {terrain_groups,    "shape_group",       7},
        {terrain_groups,    "link_last",         json::array({0, 0, 56})},
        {terrain_groups,    "promoted",          7},
        {replacement_rules, "primary",           56},
        {unit_types,        "stealth_version",   56}
    };
    for (const auto& [file, key, value] : cases) {
        const std::vector<Definition_text> texts = change_file(file, set_unit(1, key, value));
        ASSERT_NO_FATAL_FAILURE(write(texts));
        const std::string error = find_error();
        EXPECT_NE(error.find(key), std::string::npos) << key << ": " << error;
        EXPECT_NE(error.find(texts[file].name), std::string::npos) << error;
    }
}

// What only a game can not take can be repaired with the editors
TEST_F(Own_definitions, groups_that_no_game_takes_are_told_and_can_be_repaired)
{
    const std::vector<std::pair<std::function<void(json&)>, std::string>> cases{
        {set_unit(2, "base_terrain_type", 20),                          "base_terrain_type is that of group 0 too"},
        {set_unit(2, "link_group", json::array({7, -1, -1})),           "link_group is 7"},
        {[](json& list) -> void { list.push_back(list[0]); },           "8 terrain groups"}
    };
    for (const std::pair<std::function<void(json&)>, std::string>& item : cases) {
        dismiss_notices();
        ASSERT_NO_FATAL_FAILURE(write(change_file(terrain_groups, item.first)));
        EXPECT_EQ(find_error(), "");
        std::string notice;
        ASSERT_TRUE(erhe::file::get_file_notice(notice)) << item.second;
        EXPECT_NE(notice.find(item.second), std::string::npos) << notice;
    }
}

TEST_F(Own_definitions, a_save_that_the_next_start_would_refuse_is_not_written)
{
    ASSERT_NO_FATAL_FAILURE(write(get_tiles().get_definition_texts()));
    Tiles             tiles{directory};
    const std::string before = erhe::file::read("test", directory / c_unit_types_file).value_or("");
    ASSERT_FALSE(before.empty());

    const int stealth_version = tiles.get_unit_type(3).stealth_version;
    tiles.get_unit_type(3).stealth_version = 200;
    tiles.save_unit_defs();
    EXPECT_EQ(erhe::file::read("test", directory / c_unit_types_file).value_or(""), before);
    std::string notice;
    ASSERT_TRUE(erhe::file::get_file_notice(notice));
    EXPECT_NE(notice.find("stealth_version is 200"), std::string::npos) << notice;
    dismiss_notices();

    tiles.save_terrain_defs(); // the other files can be saved
    EXPECT_FALSE(erhe::file::get_file_notice(notice)) << notice;

    tiles.get_unit_type(3).stealth_version = stealth_version;
    tiles.get_unit_type(3).vision_range[0] = 7;
    tiles.save_unit_defs();
    EXPECT_FALSE(erhe::file::get_file_notice(notice)) << notice;
    EXPECT_EQ(find_error(), "");
    EXPECT_EQ(Tiles{directory}.get_unit_type(3).vision_range[0], 7);

    // Two groups with one base terrain are for the author of the types to repair, now or later
    tiles.get_terrain_group(2).base_terrain_type = tiles.get_terrain_group(0).base_terrain_type;
    tiles.save_terrain_group_defs();
    EXPECT_EQ(find_error(), "");
    EXPECT_EQ(Tiles{directory}.get_terrain_group(2).base_terrain_type, tiles.get_terrain_group(0).base_terrain_type);
}

} // namespace power_deluxe::test
