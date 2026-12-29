#include "unit_commands.hpp"

#include "file_util.hpp"
#include "tiles.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <string>

namespace power_deluxe::test {

namespace {

[[nodiscard]] auto count(const Unit_command_places& places, const Unit_command command) -> std::ptrdiff_t
{
    return std::count(places.begin(), places.end(), command);
}

}

TEST(Unit_commands, every_type_has_all_its_commands_at_their_places)
{
    const Tiles tiles{POWER_DELUXE_TEST_RESOURCE_DIR}; // the usual rules
    std::array<int, unit_command_count> usual_places;
    usual_places.fill(-1);
    int largest = 0;
    for (unit_t type = 1; type < static_cast<unit_t>(tiles.get_unit_type_count()); ++type) {
        const Unit_type& unit_type = tiles.get_unit_type(type);
        if (unit_type.name.empty()) {
            continue;
        }
        const Unit_command_places places = get_command_places(tiles, unit_type);
        int command_count = 0;
        for (int i = 1; i < unit_command_count; ++i) {
            const Unit_command command = static_cast<Unit_command>(i);
            const bool         has_it  = has_command(tiles, unit_type, command);
            EXPECT_EQ(count(places, command), has_it ? 1 : 0) << unit_type.name << ": " << c_str(command);
            if (!has_it) {
                continue;
            }
            ++command_count;
            const int place = static_cast<int>(std::find(places.begin(), places.end(), command) - places.begin());
            int&      usual = usual_places[static_cast<std::size_t>(i)];
            EXPECT_TRUE((usual == -1) || (usual == place)) << unit_type.name << ": " << c_str(command) << " at " << place << ", not " << usual;
            usual = place;
        }
        largest = std::max(largest, command_count);
    }
    EXPECT_EQ(largest, static_cast<int>(touch_command_count)); // the Engineers
    for (int i = 1; i < unit_command_count; ++i) {
        EXPECT_NE(usual_places[static_cast<std::size_t>(i)], -1) << c_str(static_cast<Unit_command>(i)) << " of no type";
    }
}

TEST(Unit_commands, a_type_of_other_rules_gets_a_free_place)
{
    const Tiles tiles{POWER_DELUXE_TEST_RESOURCE_DIR};
    Unit_type   unit_type = tiles.get_unit_type(22); // Submarine: fires and dives
    unit_type.cargo_space = 1;
    const Unit_command_places places = get_command_places(tiles, unit_type);
    EXPECT_EQ(count(places, Unit_command::load),        1);
    EXPECT_EQ(count(places, Unit_command::change_mode), 1);
}

TEST(Unit_commands, a_city_has_none)
{
    const Tiles               tiles{POWER_DELUXE_TEST_RESOURCE_DIR};
    const Unit_command_places places = get_command_places(tiles, tiles.get_unit_type(tiles.get_city_unit_type(4)));
    EXPECT_EQ(count(places, Unit_command::none), static_cast<std::ptrdiff_t>(places.size()));
}

} // namespace power_deluxe::test
