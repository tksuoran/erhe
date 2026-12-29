#include "city_names.hpp"

#include "random.hpp"
#include "types.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>
#include <utility>

namespace power_deluxe {

namespace {

constexpr std::array c_city_names{
    "Aarhus",     "Alexandria", "Amsterdam",  "Ankara",     "Antwerp",    "Athens",     "Baghdad",    "Baku",
    "Barcelona",  "Basel",      "Belfast",    "Belgrade",   "Bergen",     "Berlin",     "Bern",       "Bilbao",
    "Bologna",    "Bordeaux",   "Bremen",     "Bristol",    "Brno",       "Brussels",   "Bucharest",  "Budapest",
    "Cairo",      "Calais",     "Cardiff",    "Cologne",    "Copenhagen", "Cork",       "Corinth",    "Damascus",
    "Dresden",    "Dublin",     "Edinburgh",  "Florence",   "Frankfurt",  "Gdansk",     "Geneva",     "Genoa",
    "Ghent",      "Gibraltar",  "Glasgow",    "Gothenburg", "Granada",    "Hamburg",    "Hanover",    "Helsinki",
    "Istanbul",   "Jerusalem",  "Kaunas",     "Kiel",       "Krakow",     "Kuopio",     "Kyiv",       "Leipzig",
    "Lille",      "Lisbon",     "Liverpool",  "Ljubljana",  "London",     "Lyon",       "Madrid",     "Malaga",
    "Malmo",      "Manchester", "Marseille",  "Milan",      "Minsk",      "Munich",     "Nantes",     "Naples",
    "Narvik",     "Nuremberg",  "Odesa",      "Oslo",       "Oulu",       "Palermo",    "Paris",      "Plovdiv",
    "Porto",      "Prague",     "Reykjavik",  "Riga",       "Rome",       "Rotterdam",  "Salzburg",   "Sarajevo",
    "Seville",    "Skopje",     "Sofia",      "Stockholm",  "Strasbourg", "Tallinn",    "Tampere",    "Tbilisi",
    "Tirana",     "Toulouse",   "Trieste",    "Tripoli",    "Tromso",     "Trondheim",  "Tunis",      "Turin",
    "Turku",      "Uppsala",    "Utrecht",    "Vaasa",      "Valencia",   "Valletta",   "Varna",      "Venice",
    "Vienna",     "Vilnius",    "Warsaw",     "Yerevan",    "York",       "Zagreb",     "Zaragoza",   "Zurich"
};

[[nodiscard]] constexpr auto are_valid_and_different() -> bool
{
    for (std::size_t i = 0; i < c_city_names.size(); ++i) {
        const std::string_view name{c_city_names[i]};
        if (name.empty() || (name.size() > static_cast<std::size_t>(max_name_length))) {
            return false;
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (name == std::string_view{c_city_names[j]}) {
                return false;
            }
        }
    }
    return true;
}

static_assert(are_valid_and_different());
static_assert(c_city_names.size() >= static_cast<std::size_t>(max_city_count));

}

auto is_location_before(const Tile_coordinate lhs, const Tile_coordinate rhs) -> bool
{
    return (lhs.y < rhs.y) || ((lhs.y == rhs.y) && (lhs.x < rhs.x));
}

auto find_city_name(const std::span<const City_name> city_names, const Tile_coordinate location) -> const std::string*
{
    const std::span<const City_name>::iterator i = std::lower_bound(
        city_names.begin(),
        city_names.end(),
        location,
        [](const City_name& city_name, const Tile_coordinate value) -> bool { return is_location_before(city_name.location, value); }
    );
    return ((i != city_names.end()) && (i->location == location)) ? &i->name : nullptr;
}

void set_city_name(std::vector<City_name>& city_names, const City_name& city_name)
{
    const std::vector<City_name>::iterator i = std::lower_bound(
        city_names.begin(),
        city_names.end(),
        city_name.location,
        [](const City_name& lhs, const Tile_coordinate value) -> bool { return is_location_before(lhs.location, value); }
    );
    if ((i != city_names.end()) && (i->location == city_name.location)) {
        i->name = city_name.name;
    } else {
        city_names.insert(i, city_name);
    }
}

auto draw_city_names(Random& random, const int count) -> std::vector<std::string>
{
    ERHE_VERIFY((count >= 0) && (count <= max_city_count));
    std::vector<std::string> names{c_city_names.begin(), c_city_names.end()};
    const int                name_count = static_cast<int>(names.size());
    for (int i = 0; i < count; ++i) {
        std::swap(names[i], names[i + random.uniform(name_count - i)]);
    }
    names.resize(count);
    return names;
}

} // namespace power_deluxe
