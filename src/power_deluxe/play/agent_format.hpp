#pragma once

#include "coordinate.hpp"
#include "types.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace power_deluxe {

class Map;
class Route;
class Tiles;
class Unit;
class Way_damage;

// The words that all texts for agents have in common (doc/power_deluxe.md "Texts for agents")

enum class Type_match : unsigned int {
    none = 0,
    one,
    several
};

// Names of the unit and terrain types as one word of letters, digits and '_'; terrains with other values have other names
class Agent_names
{
public:
    explicit Agent_names(const Tiles& tiles);

    [[nodiscard]] auto get_unit_type   (unit_t type) const -> const std::string&;
    [[nodiscard]] auto get_terrain_type(terrain_t terrain) const -> const std::string&;

    // A type that can be produced by its name or the beginning of it, whatever the case and the punctuation; out_type only for Type_match::one
    [[nodiscard]] auto find_product(const Tiles& tiles, std::string_view text, unit_t& out_type) const -> Type_match;

private:
    std::vector<std::string> m_unit_types;
    std::vector<std::string> m_terrain_types;
};

// What a player wrote, in quotes and on one line: nothing in it can end the quotes, break the line or be invisible
[[nodiscard]] auto quote_name(std::string_view name) -> std::string;

// The same for a message of a player, in which nothing can look like the end of the quotes or like a tag either
[[nodiscard]] auto quote_message(std::string_view text) -> std::string;

// What an agent wrote, cut to max_length characters of ASCII, for an error about it
[[nodiscard]] auto echo_text(std::string_view text, std::size_t max_length = 40) -> std::string;

[[nodiscard]] auto to_text       (Tile_coordinate position) -> std::string;                           // 12,5
[[nodiscard]] auto get_direction_name(direction_t direction) -> const char*; // NE
[[nodiscard]] auto get_direction (const Map& map, Tile_coordinate from, Tile_coordinate to) -> direction_t; // the nearest of the six; north for the same hex
[[nodiscard]] auto get_offset    (const Map& map, Tile_coordinate from, Tile_coordinate to) -> std::string; // NE3, or 0
[[nodiscard]] auto to_unit_text  (unit_id_t id) -> std::string;                                       // u7
[[nodiscard]] auto to_player_text(int player) -> std::string;                                         // P1 is player 0

// Empty when the text is not exactly that
[[nodiscard]] auto parse_player   (std::string_view text) -> std::optional<int>; // P1 is 0; the game can have fewer players
[[nodiscard]] auto parse_direction(std::string_view text) -> std::optional<direction_t>;
[[nodiscard]] auto parse_unit     (std::string_view text) -> std::optional<unit_id_t>;
[[nodiscard]] auto parse_hex      (std::string_view text) -> std::optional<Tile_coordinate>; // on any map

// "hp0/33 (falls with its last defender)": of a city without hit points left (rule R9)
[[nodiscard]] auto describe_worn_city(const Tiles& tiles, unit_t type) -> std::string;

// "its fuel 5 is used up at 3,4 and it is lost", or what it has left at the end and what the way back takes; for a type with a tank
[[nodiscard]] auto describe_fuel(const Tiles& tiles, const Unit& unit, const Route& route) -> std::string;

// ", terrain on the way can take up to 4 of its 5 hp", and where the unit may have to stop; empty when the terrain does nothing
[[nodiscard]] auto describe_way_damage(const Way_damage& damage, int hit_points) -> std::string;

} // namespace power_deluxe
