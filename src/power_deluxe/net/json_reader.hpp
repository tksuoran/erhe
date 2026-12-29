#pragma once

// Reading and writing the JSON of the protocol and of recording files

#include "definitions.hpp"
#include "game_event.hpp"
#include "game_rules.hpp"
#include "protocol.hpp"
#include "types.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace power_deluxe {

using Json = nlohmann::json;

constexpr int int_min = std::numeric_limits<int>::min();
constexpr int int_max = std::numeric_limits<int>::max();

// Counted before parsing, since the parser has no limit
[[nodiscard]] auto is_too_deep(std::string_view text, int max_depth = max_message_depth) -> bool;

// Refuses overlong forms, surrogates and values above U+10FFFF

// A discarded value for text that is too deep or not JSON
[[nodiscard]] auto parse(std::string_view text) -> Json;

// Reads the fields of an untrusted object. After the first bad field everything reads as 0 or empty.
class Json_reader
{
public:
    explicit Json_reader(const Json& json)
        : m_json {json}
        , m_is_ok{json.is_object()}
    {
    }

    [[nodiscard]] auto is_ok() const -> bool { return m_is_ok; }

    void fail() { m_is_ok = false; }

    [[nodiscard]] auto has(const char* const key) const -> bool
    {
        return m_is_ok && m_json.contains(key);
    }

    // Any integer type that holds min ... max
    [[nodiscard]] auto to_integer(const Json& value, const int64_t min, const int64_t max) -> int64_t
    {
        if (value.is_number_unsigned()) {
            const uint64_t number = value.get<uint64_t>();
            if ((max >= 0) && (number <= static_cast<uint64_t>(max)) && ((min <= 0) || (number >= static_cast<uint64_t>(min)))) {
                return static_cast<int64_t>(number);
            }
        } else if (value.is_number_integer()) {
            const int64_t number = value.get<int64_t>();
            if ((number >= min) && (number <= max)) {
                return number;
            }
        }
        fail();
        return 0;
    }

    [[nodiscard]] auto get_integer(const char* const key, const int min = int_min, const int max = int_max) -> int
    {
        const Json* const value = find(key);
        return (value != nullptr) ? static_cast<int>(to_integer(*value, min, max)) : 0;
    }

    [[nodiscard]] auto get_u32(const char* const key) -> uint32_t
    {
        const Json* const value = find(key);
        return (value != nullptr) ? static_cast<uint32_t>(to_integer(*value, 0, std::numeric_limits<uint32_t>::max())) : 0u;
    }

    [[nodiscard]] auto get_u64(const char* const key) -> uint64_t
    {
        const Json* const value = find(key);
        if ((value != nullptr) && !value->is_number_unsigned()) {
            fail();
        }
        return m_is_ok ? value->get<uint64_t>() : 0u;
    }

    [[nodiscard]] auto get_boolean(const char* const key) -> bool
    {
        const Json* const value = find(key);
        if ((value != nullptr) && !value->is_boolean()) {
            fail();
        }
        return m_is_ok && value->get<bool>();
    }

    [[nodiscard]] auto get_string(const char* const key) -> std::string
    {
        const Json* const value = find(key);
        if ((value != nullptr) && !value->is_string()) {
            fail();
        }
        return m_is_ok ? value->get<std::string>() : std::string{};
    }

    // An empty array when the field is not one
    [[nodiscard]] auto get_array(const char* const key) -> const Json&
    {
        static const Json empty = Json::array();
        const Json* const value = find(key);
        if ((value != nullptr) && !value->is_array()) {
            fail();
        }
        return m_is_ok ? *value : empty;
    }

    // An array of groups of count integers, without the inner brackets
    [[nodiscard]] auto get_groups(const char* const key, const std::size_t count) -> const Json&
    {
        const Json& array = get_array(key);
        if ((array.size() % count) != 0) {
            fail();
        }
        return array;
    }

    [[nodiscard]] auto get_strings(const char* const key, const std::size_t max_count) -> std::vector<std::string>
    {
        const Json&              array = get_array(key);
        std::vector<std::string> strings;
        if (array.size() > max_count) {
            fail();
        }
        for (const Json& value : array) {
            if (!m_is_ok || !value.is_string()) {
                fail();
                return {};
            }
            strings.push_back(value.get<std::string>());
        }
        return strings;
    }

    // 1 to max_player_count names
    [[nodiscard]] auto get_player_names(const char* const key) -> std::vector<std::string>
    {
        std::vector<std::string> names = get_strings(key, max_player_count);
        if (names.empty() || !std::all_of(names.begin(), names.end(), [](const std::string& name) -> bool { return is_valid_player_name(name); })) {
            fail();
        }
        return names;
    }

    [[nodiscard]] auto get_style(const char* const key) -> std::string
    {
        std::string style = get_string(key);
        if (!is_valid_style(style)) {
            fail();
        }
        return style;
    }

    [[nodiscard]] auto get_style_display(const char* const key) -> Style_display
    {
        return static_cast<Style_display>(get_integer(key, 0, static_cast<int>(Style_display::by_seed)));
    }

    // One for each player name
    [[nodiscard]] auto get_player_kinds(const char* const key, const std::size_t count) -> std::vector<Seat_kind>
    {
        const Json&            array = get_array(key);
        std::vector<Seat_kind> kinds;
        if (array.size() != count) {
            fail();
        }
        for (std::size_t i = 0; m_is_ok && (i < array.size()); ++i) {
            kinds.push_back(static_cast<Seat_kind>(to_integer(array[i], 0, static_cast<int>(Seat_kind::bot))));
        }
        return kinds;
    }

    [[nodiscard]] auto get_host_role(const char* const key) -> Host_role
    {
        return static_cast<Host_role>(get_integer(key, 0, static_cast<int>(Host_role::observer)));
    }

    [[nodiscard]] auto get_unit_mode(const char* const key) -> Unit_mode
    {
        return static_cast<Unit_mode>(get_integer(key, 0, static_cast<int>(Unit_mode::low)));
    }

    [[nodiscard]] auto get_building(const char* const key) -> Building
    {
        return static_cast<Building>(get_integer(key, 0, static_cast<int>(Building::demolition)));
    }

    [[nodiscard]] auto get_ids(const char* const key) -> std::vector<unit_id_t>
    {
        std::vector<unit_id_t> ids;
        for (const Json& value : get_array(key)) {
            ids.push_back(static_cast<unit_id_t>(to_integer(value, 0, std::numeric_limits<unit_id_t>::max())));
        }
        return ids;
    }

    [[nodiscard]] auto get_players(const char* const key) -> std::vector<int>
    {
        const Json&      array = get_array(key);
        std::vector<int> players;
        if (array.size() > static_cast<std::size_t>(max_player_count)) {
            fail();
        }
        for (std::size_t i = 0; m_is_ok && (i < array.size()); ++i) {
            players.push_back(static_cast<int>(to_integer(array[i], 0, max_player_count - 1)));
        }
        return players;
    }

    [[nodiscard]] auto to_coordinate(const Json& x, const Json& y) -> Tile_coordinate
    {
        constexpr int64_t min = std::numeric_limits<coordinate_t>::min();
        constexpr int64_t max = std::numeric_limits<coordinate_t>::max();
        return Tile_coordinate{
            static_cast<coordinate_t>(to_integer(x, min, max)),
            static_cast<coordinate_t>(to_integer(y, min, max))
        };
    }

    [[nodiscard]] auto get_coordinates(const char* const key) -> std::vector<Tile_coordinate>
    {
        const Json&                  array = get_groups(key, 2);
        std::vector<Tile_coordinate> coordinates;
        for (std::size_t i = 0; m_is_ok && (i < array.size()); i += 2) {
            coordinates.push_back(to_coordinate(array[i], array[i + 1]));
        }
        return coordinates;
    }

    [[nodiscard]] auto get_coordinate(const char* const key) -> Tile_coordinate
    {
        const Json& array = get_array(key);
        if (array.size() != 2) {
            fail();
        }
        return m_is_ok ? to_coordinate(array[0], array[1]) : Tile_coordinate{};
    }

private:
    [[nodiscard]] auto find(const char* const key) -> const Json*
    {
        if (!m_is_ok) {
            return nullptr;
        }
        const Json::const_iterator i = m_json.find(key);
        if (i == m_json.end()) {
            fail();
            return nullptr;
        }
        return &*i;
    }

    const Json& m_json;
    bool        m_is_ok;
};

[[nodiscard]] auto to_json(Tile_coordinate position) -> Json;
[[nodiscard]] auto to_json(const Game_command& command) -> Json;
[[nodiscard]] auto read_command(Json_reader& reader) -> Game_command;

// The names and texts of definition files; the reader fails when they are no list of them. make_tiles() checks what is in them.
[[nodiscard]] auto to_json(std::span<const Definition_text> texts) -> Json;
[[nodiscard]] auto read_definition_texts(Json_reader& reader, const char* key) -> std::vector<Definition_text>;

// The participants and the strikes of an event as plain numbers, since a battle can have thousands; nothing when there are none
void add_battle (Json& json, const std::vector<Battle_participant>& participants, const std::vector<Strike>& strikes);
void read_battle(Json_reader& reader, std::vector<Battle_participant>& out_participants, std::vector<Strike>& out_strikes);

} // namespace power_deluxe
