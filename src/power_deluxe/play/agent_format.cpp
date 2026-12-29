#include "agent_format.hpp"

#include "game_state.hpp"
#include "map.hpp"
#include "path_search.hpp"
#include "route_planner.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <system_error>
#include <tuple>

namespace power_deluxe {

namespace {

constexpr std::array<const char*, direction_count> c_directions{"N", "NE", "SE", "S", "SW", "NW"};

[[nodiscard]] auto is_letter_or_digit(const char c) -> bool
{
    return ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9'));
}

[[nodiscard]] auto to_lower(const char c) -> char
{
    return ((c >= 'A') && (c <= 'Z')) ? static_cast<char>(c - 'A' + 'a') : c;
}

// Whatever is no letter and no digit becomes one '_', and nothing at the ends
[[nodiscard]] auto make_word(const std::string_view name) -> std::string
{
    std::string word;
    bool        has_gap = false;
    for (const char c : name) {
        if (!is_letter_or_digit(c)) {
            has_gap = !word.empty();
            continue;
        }
        if (has_gap) {
            word += '_';
            has_gap = false;
        }
        word += c;
    }
    return word;
}

[[nodiscard]] auto make_key(const std::string_view text) -> std::string
{
    std::string key;
    for (const char c : text) {
        if (is_letter_or_digit(c)) {
            key += to_lower(c);
        }
    }
    return key;
}

[[nodiscard]] auto get_rule_values(const Terrain_type& type) -> std::tuple<uint32_t, int, int, int>
{
    return {type.move_type_allow_mask, type.move_cost, type.threat, type.defence_bonus};
}

// The length of the UTF-8 sequence at the beginning of the text and its character; 0 when it is not valid
[[nodiscard]] auto decode(const std::string_view text, uint32_t& out_character) -> std::size_t
{
    const auto get_byte = [text](const std::size_t index) -> uint32_t { return static_cast<uint32_t>(static_cast<unsigned char>(text[index])); };
    const uint32_t    first  = get_byte(0);
    const std::size_t length = (first < 0x80u) ? 1 : ((first >> 5u) == 0x06u) ? 2 : ((first >> 4u) == 0x0eu) ? 3 : ((first >> 3u) == 0x1eu) ? 4 : 0;
    if ((length == 0) || (length > text.size())) {
        return 0;
    }
    out_character = (length == 1) ? first : (first & (0x7fu >> length));
    for (std::size_t i = 1; i < length; ++i) {
        if ((get_byte(i) & 0xc0u) != 0x80u) {
            return 0;
        }
        out_character = (out_character << 6u) | (get_byte(i) & 0x3fu);
    }
    return length;
}

class Character_range
{
public:
    uint32_t first;
    uint32_t last;
};

// Line breaks, characters that are not shown or turn the direction of the text, and the two that the quotes need
constexpr std::array c_hidden_characters{
    Character_range{0x00u,    0x1fu},
    Character_range{'"',      '"'},
    Character_range{'\\',     '\\'},
    Character_range{0x7fu,    0xa0u},
    Character_range{0xadu,    0xadu},
    Character_range{0x034fu,  0x034fu},
    Character_range{0x061cu,  0x061cu},
    Character_range{0x115fu,  0x1160u},
    Character_range{0x17b4u,  0x17b5u},
    Character_range{0x180bu,  0x180fu},
    Character_range{0x2000u,  0x200fu},
    Character_range{0x2028u,  0x202fu},
    Character_range{0x205fu,  0x206fu},
    Character_range{0x3000u,  0x3000u},
    Character_range{0x3164u,  0x3164u},
    Character_range{0xd800u,  0xf8ffu},   // surrogates, private use
    Character_range{0xfe00u,  0xfe0fu},
    Character_range{0xfeffu,  0xfeffu},
    Character_range{0xffa0u,  0xffa0u},
    Character_range{0xfff0u,  0xffffu},
    Character_range{0xe0000u, 0xffffffffu} // tags and everything behind them
};

// Characters that look like a double quote, or like the brackets of a tag
constexpr std::array c_quote_like_characters{
    Character_range{0xabu,    0xabu},
    Character_range{0xbbu,    0xbbu},
    Character_range{0x02bau,  0x02bau},
    Character_range{0x02ddu,  0x02ddu},
    Character_range{0x02eeu,  0x02eeu},
    Character_range{0x201cu,  0x201fu},
    Character_range{0x2033u,  0x2037u},
    Character_range{0x2039u,  0x203au},
    Character_range{0x275bu,  0x2760u},
    Character_range{0x276cu,  0x2771u},
    Character_range{0x27e8u,  0x27ebu},
    Character_range{0x3003u,  0x3003u},
    Character_range{0x3008u,  0x300fu},
    Character_range{0x301du,  0x301fu},
    Character_range{0xfe64u,  0xfe65u},
    Character_range{0xff02u,  0xff02u},
    Character_range{0xff1cu,  0xff1cu},
    Character_range{0xff1eu,  0xff1eu}
};

template <std::size_t Count>
[[nodiscard]] auto is_in(const std::array<Character_range, Count>& ranges, const uint32_t character) -> bool
{
    return std::any_of(ranges.begin(), ranges.end(), [character](const Character_range& range) -> bool { return (character >= range.first) && (character <= range.last); });
}

[[nodiscard]] auto is_hidden(const uint32_t character) -> bool
{
    return is_in(c_hidden_characters, character);
}

[[nodiscard]] auto parse_number(const std::string_view text) -> std::optional<uint32_t>
{
    uint32_t                     value  = 0;
    const std::from_chars_result result = std::from_chars(text.data(), text.data() + text.size(), value);
    return (!text.empty() && (result.ec == std::errc{}) && (result.ptr == (text.data() + text.size()))) ? std::optional<uint32_t>{value} : std::nullopt;
}

}

Agent_names::Agent_names(const Tiles& tiles)
{
    for (unit_t type = 0; type < static_cast<unit_t>(tiles.get_unit_type_count()); ++type) {
        const Unit_type& unit_type = tiles.get_unit_type(type);
        m_unit_types.push_back((unit_type.city_size > 0) ? fmt::format("City{}", unit_type.city_size) : make_word(unit_type.name));
    }

    const terrain_t terrain_count = static_cast<terrain_t>(tiles.get_terrain_type_count());
    for (terrain_t terrain = 0; terrain < terrain_count; ++terrain) {
        const Terrain_type& type = tiles.get_terrain_type(terrain);
        if (type.city_size > 0) {
            m_terrain_types.push_back(fmt::format("City{}", type.city_size));
            continue;
        }
        // Types of the same name are numbered by their values in the order of the types
        const std::string                                    word = make_word(type.name);
        std::vector<std::tuple<uint32_t, int, int, int>>     variants;
        for (terrain_t other = 0; other < terrain_count; ++other) {
            const Terrain_type& other_type = tiles.get_terrain_type(other);
            if ((other_type.city_size == 0) && (make_word(other_type.name) == word)) {
                if (std::find(variants.begin(), variants.end(), get_rule_values(other_type)) == variants.end()) {
                    variants.push_back(get_rule_values(other_type));
                }
            }
        }
        const std::ptrdiff_t variant = std::find(variants.begin(), variants.end(), get_rule_values(type)) - variants.begin();
        m_terrain_types.push_back((variants.size() > 1) ? fmt::format("{}{}", word, variant + 1) : word);
    }
}

auto Agent_names::get_unit_type(const unit_t type) const -> const std::string&
{
    return m_unit_types.at(static_cast<std::size_t>(type));
}

auto Agent_names::get_terrain_type(const terrain_t terrain) const -> const std::string&
{
    return m_terrain_types.at(static_cast<std::size_t>(terrain));
}

auto Agent_names::find_product(const Tiles& tiles, const std::string_view text, unit_t& out_type) const -> Type_match
{
    const std::string key         = make_key(text);
    int               match_count = 0;
    for (unit_t type = 0; type < static_cast<unit_t>(m_unit_types.size()); ++type) {
        const Unit_type& unit_type = tiles.get_unit_type(type);
        const std::string type_key = make_key(get_unit_type(type));
        if (key.empty() || (type == Unit_none) || !can_be_produced(unit_type) || !type_key.starts_with(key)) {
            continue;
        }
        out_type = type;
        if (type_key == key) {
            return Type_match::one;
        }
        ++match_count;
    }
    return (match_count == 0) ? Type_match::none : (match_count == 1) ? Type_match::one : Type_match::several;
}

auto quote_name(const std::string_view name) -> std::string
{
    std::string text{'"'};
    for (std::size_t i = 0; i < name.size();) {
        uint32_t          character = 0;
        const std::size_t length    = decode(name.substr(i), character);
        if ((length == 0) || is_hidden(character)) {
            text += '?';
        } else {
            text += name.substr(i, length);
        }
        i += std::max(length, std::size_t{1});
    }
    text += '"';
    return text;
}

auto quote_message(const std::string_view text) -> std::string
{
    std::string plain;
    for (std::size_t i = 0; i < text.size();) {
        uint32_t          character = 0;
        const std::size_t length    = decode(text.substr(i), character);
        if ((character == '"') || ((length != 0) && is_in(c_quote_like_characters, character))) {
            plain += '\'';
        } else if ((character == '<') || (character == '>')) {
            plain += (character == '<') ? '(' : ')';
        } else {
            plain += text.substr(i, std::max(length, std::size_t{1}));
        }
        i += std::max(length, std::size_t{1});
    }
    return quote_name(plain);
}

auto echo_text(const std::string_view text, const std::size_t max_length) -> std::string
{
    std::string result{'\''};
    for (const char c : text.substr(0, max_length)) {
        result += ((c >= ' ') && (c <= '~') && (c != '\'')) ? c : '?';
    }
    result += (text.size() > max_length) ? "...'" : "'";
    return result;
}

auto to_text(const Tile_coordinate position) -> std::string
{
    return fmt::format("{},{}", position.x, position.y);
}

auto get_direction_name(const direction_t direction) -> const char*
{
    return c_directions.at(static_cast<std::size_t>(direction));
}

auto get_direction(const Map& map, const Tile_coordinate from, const Tile_coordinate to) -> direction_t
{
    // As in Map::distance(): columns, and half hexes down
    const Tile_coordinate d      = map.wrap_center(to - from);
    const int             offset = !d.is_odd() ? 0 : (from.is_odd() ? 1 : -1);
    const int             dx     = d.x;
    int                   dy     = (2 * d.y) + offset;
    if (dy > map.height()) {
        dy -= 2 * map.height();
    } else if (dy < -map.height()) {
        dy += 2 * map.height();
    }
    // Twice the dot products with the six directions
    const std::array<int, direction_count> products{-2 * dy, (3 * dx) - dy, (3 * dx) + dy, 2 * dy, dy - (3 * dx), -dy - (3 * dx)};
    return static_cast<direction_t>(std::max_element(products.begin(), products.end()) - products.begin());
}

auto get_offset(const Map& map, const Tile_coordinate from, const Tile_coordinate to) -> std::string
{
    return (from == to) ? "0" : fmt::format("{}{}", get_direction_name(get_direction(map, from, to)), map.distance(from, to));
}

auto to_unit_text(const unit_id_t id) -> std::string
{
    return fmt::format("u{}", id);
}

auto to_player_text(const int player) -> std::string
{
    return fmt::format("P{}", player + 1);
}

auto parse_direction(const std::string_view text) -> std::optional<direction_t>
{
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const std::string_view name{get_direction_name(direction)};
        if (std::equal(text.begin(), text.end(), name.begin(), name.end(), [](const char a, const char b) -> bool { return to_lower(a) == to_lower(b); })) {
            return direction;
        }
    }
    return std::nullopt;
}

auto parse_player(const std::string_view text) -> std::optional<int>
{
    const std::optional<uint32_t> number = (!text.empty() && (to_lower(text.front()) == 'p')) ? parse_number(text.substr(1)) : std::nullopt;
    const bool                    is_ok  = number.has_value() && (number.value() >= 1) && (number.value() <= static_cast<uint32_t>(max_player_count));
    return is_ok ? std::optional<int>{static_cast<int>(number.value()) - 1} : std::nullopt;
}

auto parse_unit(const std::string_view text) -> std::optional<unit_id_t>
{
    return (!text.empty() && (to_lower(text.front()) == 'u')) ? parse_number(text.substr(1)) : std::nullopt;
}

auto parse_hex(const std::string_view text) -> std::optional<Tile_coordinate>
{
    const std::size_t comma = text.find(',');
    if (comma == std::string_view::npos) {
        return std::nullopt;
    }
    const std::optional<uint32_t> x = parse_number(text.substr(0, comma));
    const std::optional<uint32_t> y = parse_number(text.substr(comma + 1));
    constexpr uint32_t            max_coordinate = 0x7fffu;
    if (!x.has_value() || !y.has_value() || (x.value() > max_coordinate) || (y.value() > max_coordinate)) {
        return std::nullopt;
    }
    return Tile_coordinate{static_cast<coordinate_t>(x.value()), static_cast<coordinate_t>(y.value())};
}

auto describe_worn_city(const Tiles& tiles, const unit_t type) -> std::string
{
    return fmt::format("hp0/{} (falls with its last defender)", tiles.get_unit_type(type).hit_points);
}

auto describe_fuel(const Tiles& tiles, const Unit& unit, const Route& route) -> std::string
{
    if (route.progress.dry_hex.has_value()) {
        return fmt::format(
            "its fuel {} is used up at {} and it is {}", unit.fuel, to_text(route.progress.dry_hex.value()), is_aircraft(tiles.get_unit_type(unit.type)) ? "lost" : "stuck"
        );
    }
    const std::string left = fmt::format("fuel {} of {} at the end", route.progress.fuel, tiles.get_unit_type(unit.type).fuel);
    if (!route.way_back.has_value()) {
        return left + ", no explored way from there to an own city or carrier";
    }
    const Way_back& way_back = route.way_back.value();
    const std::string place  = (way_back.carrier != no_unit_id) ? "your carrier " + to_unit_text(way_back.carrier) : std::string{"your city"};
    return (way_back.steps == 0)
        ? fmt::format("{}, at {}", left, place)
        : fmt::format("{}, {} needed to {} at {}", left, way_back.steps, place, to_text(way_back.place));
}

auto describe_way_damage(const Way_damage& damage, const int hit_points) -> std::string
{
    std::string text;
    if (damage.max_damage > 0) {
        text += fmt::format(", terrain on the way can take up to {} of its {} hp", damage.max_damage, hit_points);
    }
    if (damage.stop_hex.has_value()) {
        text += fmt::format(", it stops before {} if that hex could destroy it then", to_text(damage.stop_hex.value()));
    }
    return text;
}

} // namespace power_deluxe
