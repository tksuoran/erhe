#pragma once

// The unit and terrain types as the texts of their files, and the checks of texts that came with a game (doc/power_deluxe.md "Definitions")

#include "terrain_type.hpp"
#include "unit_type.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace power_deluxe {

constexpr const char* c_terrain_types_file             = "terrain_types_v5.json";
constexpr const char* c_terrain_groups_file            = "terrain_groups_v1.json";
constexpr const char* c_terrain_replacement_rules_file = "terrain_replacement_rules_v1.json";
constexpr const char* c_unit_types_file                = "unit_types_v2.json";

constexpr std::size_t definition_file_count    = 4;
constexpr std::size_t max_definition_text_size = 1024 * 1024; // bytes of all of them
constexpr int         max_strike_result        = 2000;        // of any definitions; the battle oracle has a probability for each, and Strike_values fit an int

// A definition file
class Definition_text
{
public:
    std::string name;
    std::string text;

    auto operator==(const Definition_text& other) const -> bool = default;
};

class Definitions
{
public:
    std::vector<Terrain_type>             terrain_types;
    std::vector<Terrain_group>            terrain_groups;
    std::vector<Terrain_replacement_rule> terrain_replacement_rules;
    std::vector<Unit_type>                unit_types;
};

// The reason why a text is not that of its file, or empty. The values are not checked.
[[nodiscard]] auto read_terrain_types            (std::string_view text, std::vector<Terrain_type>&             out_types ) -> std::optional<std::string>;
[[nodiscard]] auto read_terrain_groups           (std::string_view text, std::vector<Terrain_group>&            out_groups) -> std::optional<std::string>;
[[nodiscard]] auto read_terrain_replacement_rules(std::string_view text, std::vector<Terrain_replacement_rule>& out_rules ) -> std::optional<std::string>;
[[nodiscard]] auto read_unit_types               (std::string_view text, std::vector<Unit_type>&                out_types ) -> std::optional<std::string>;

[[nodiscard]] auto write_terrain_types            (std::span<const Terrain_type>             types ) -> std::string;
[[nodiscard]] auto write_terrain_groups           (std::span<const Terrain_group>            groups) -> std::string;
[[nodiscard]] auto write_terrain_replacement_rules(std::span<const Terrain_replacement_rule> rules ) -> std::string;
[[nodiscard]] auto write_unit_types               (std::span<const Unit_type>                types ) -> std::string;

// The part that every use of Tiles relies on, the editors too: the number of terrain types, and that each index names something that exists
[[nodiscard]] auto find_reference_error(const Definitions& definitions) -> std::optional<std::string>;
// The same for the values of one file
[[nodiscard]] auto find_reference_error(const Definitions& definitions, std::string_view file_name) -> std::optional<std::string>;
// Why no game can be played with them: a value that the rules, the bot or the drawing can not take; or empty
[[nodiscard]] auto find_definition_error(const Definitions& definitions) -> std::optional<std::string>;

// Untrusted texts of all files: reads and checks them. The reason names the file, the type and the field.
[[nodiscard]] auto read_definitions(std::span<const Definition_text> texts, Definitions& out_definitions) -> std::optional<std::string>;

} // namespace power_deluxe
