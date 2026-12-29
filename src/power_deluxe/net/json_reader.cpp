#include "json_reader.hpp"

#include <type_traits>
#include <utility>

namespace power_deluxe {

// Counted before parsing, since the parser has no limit
auto is_too_deep(const std::string_view text, const int max_depth) -> bool
{
    int  depth     = 0;
    bool in_string = false;
    bool escaped   = false;
    for (const char c : text) {
        if (in_string) {
            if (escaped) {
                escaped = false;
            } else if (c == '\\') {
                escaped = true;
            } else if (c == '"') {
                in_string = false;
            }
        } else if (c == '"') {
            in_string = true;
        } else if ((c == '[') || (c == '{')) {
            ++depth;
            if (depth > max_depth) {
                return true;
            }
        } else if ((c == ']') || (c == '}')) {
            --depth;
        }
    }
    return false;
}

auto parse(const std::string_view text) -> Json
{
    if (is_too_deep(text)) {
        return Json(Json::value_t::discarded); // braces would make an array
    }
    return Json::parse(text.begin(), text.end(), nullptr, false);
}

auto to_json(const Tile_coordinate position) -> Json
{
    return Json::array({position.x, position.y});
}

auto to_json(const Game_command& command) -> Json
{
    return std::visit(
        [](const auto& concrete_command) -> Json {
            using Command = std::decay_t<decltype(concrete_command)>;
            if constexpr (std::is_same_v<Command, Move_command>) {
                return Json{{"name", "move"}, {"unit", concrete_command.unit}, {"target", to_json(concrete_command.target)}};
            } else if constexpr (std::is_same_v<Command, End_round_command>) {
                return Json::object({{"name", "end_round"}});
            } else if constexpr (std::is_same_v<Command, Set_production_command>) {
                return Json{{"name", "set_production"}, {"city", concrete_command.city}, {"unit_type", concrete_command.type}};
            } else if constexpr (std::is_same_v<Command, Pause_city_command>) {
                return Json{{"name", "pause_city"}, {"city", concrete_command.city}, {"turns", concrete_command.turns}};
            } else if constexpr (std::is_same_v<Command, Capture_command>) {
                return Json{{"name", "capture"}, {"unit", concrete_command.unit}, {"city_name", concrete_command.name}};
            } else if constexpr (std::is_same_v<Command, Rename_city_command>) {
                return Json{{"name", "rename_city"}, {"city", concrete_command.city}, {"city_name", concrete_command.name}};
            } else if constexpr (std::is_same_v<Command, Load_command>) {
                return Json{{"name", "load"}, {"carrier", concrete_command.carrier}, {"unit", concrete_command.unit}};
            } else if constexpr (std::is_same_v<Command, Unload_command>) {
                return Json{{"name", "unload"}, {"unit", concrete_command.unit}, {"target", to_json(concrete_command.target)}};
            } else if constexpr (std::is_same_v<Command, Ranged_attack_command>) {
                return Json{{"name", "ranged_attack"}, {"unit", concrete_command.unit}, {"target", to_json(concrete_command.target)}};
            } else if constexpr (std::is_same_v<Command, Set_mode_command>) {
                return Json{{"name", "set_mode"}, {"unit", concrete_command.unit}, {"mode", static_cast<unsigned int>(concrete_command.mode)}};
            } else if constexpr (std::is_same_v<Command, Disband_command>) {
                return Json{{"name", "disband"}, {"unit", concrete_command.unit}};
            } else if constexpr (std::is_same_v<Command, Build_command>) {
                Json json{{"name", "build"}, {"unit", concrete_command.unit}, {"building", static_cast<unsigned int>(concrete_command.building)}};
                if (concrete_command.target.has_value()) {
                    json["target"] = to_json(concrete_command.target.value());
                }
                return json;
            } else {
                static_assert(std::is_same_v<Command, Resign_command>);
                return Json::object({{"name", "resign"}});
            }
        },
        command
    );
}

auto read_command(Json_reader& reader) -> Game_command
{
    const std::string name = reader.get_string("name");
    if (name == "move") {
        return Move_command{.unit = reader.get_u32("unit"), .target = reader.get_coordinate("target")};
    }
    if (name == "end_round") {
        return End_round_command{};
    }
    if (name == "set_production") {
        return Set_production_command{.city = reader.get_u32("city"), .type = reader.get_integer("unit_type")};
    }
    if (name == "pause_city") {
        return Pause_city_command{.city = reader.get_u32("city"), .turns = reader.get_integer("turns")};
    }
    if (name == "capture") {
        return Capture_command{.unit = reader.get_u32("unit"), .name = reader.get_string("city_name")};
    }
    if (name == "rename_city") {
        return Rename_city_command{.city = reader.get_u32("city"), .name = reader.get_string("city_name")};
    }
    if (name == "load") {
        return Load_command{.carrier = reader.get_u32("carrier"), .unit = reader.get_u32("unit")};
    }
    if (name == "unload") {
        return Unload_command{.unit = reader.get_u32("unit"), .target = reader.get_coordinate("target")};
    }
    if (name == "ranged_attack") {
        return Ranged_attack_command{.unit = reader.get_u32("unit"), .target = reader.get_coordinate("target")};
    }
    if (name == "set_mode") {
        return Set_mode_command{.unit = reader.get_u32("unit"), .mode = reader.get_unit_mode("mode")};
    }
    if (name == "disband") {
        return Disband_command{.unit = reader.get_u32("unit")};
    }
    if (name == "build") {
        Build_command command{.unit = reader.get_u32("unit"), .building = reader.get_building("building")};
        if (reader.has("target")) {
            command.target = reader.get_coordinate("target");
        }
        return command;
    }
    if (name == "resign") {
        return Resign_command{};
    }
    reader.fail();
    return End_round_command{};
}

auto to_json(const std::span<const Definition_text> texts) -> Json
{
    Json json = Json::array();
    for (const Definition_text& text : texts) {
        json.push_back(Json{{"name", text.name}, {"text", text.text}});
    }
    return json;
}

auto read_definition_texts(Json_reader& reader, const char* const key) -> std::vector<Definition_text>
{
    constexpr std::size_t        max_file_count = 16; // more than any version has
    const Json&                  array          = reader.get_array(key);
    std::vector<Definition_text> texts;
    if (array.size() > max_file_count) {
        reader.fail();
    }
    for (std::size_t i = 0; reader.is_ok() && (i < array.size()); ++i) {
        Json_reader entry{array[i]};
        texts.push_back(Definition_text{.name = entry.get_string("name"), .text = entry.get_string("text")});
        if (!entry.is_ok()) {
            reader.fail();
        }
    }
    return texts;
}

namespace {

constexpr std::size_t participant_value_count = 4;
constexpr std::size_t strike_value_count      = 3;

}

void add_battle(Json& json, const std::vector<Battle_participant>& participants, const std::vector<Strike>& strikes)
{
    if (participants.empty()) {
        return;
    }
    Json participant_values = Json::array();
    for (const Battle_participant& participant : participants) {
        participant_values.push_back(participant.unit);
        participant_values.push_back(participant.unit_type);
        participant_values.push_back(static_cast<unsigned int>(participant.side));
        participant_values.push_back(participant.seen_by);
    }
    Json strike_values = Json::array();
    for (const Strike& strike : strikes) {
        strike_values.push_back(strike.striker);
        strike_values.push_back(strike.target);
        strike_values.push_back(strike.damage);
    }
    json["participants"] = std::move(participant_values);
    json["strikes"]      = std::move(strike_values);
}

void read_battle(Json_reader& reader, std::vector<Battle_participant>& out_participants, std::vector<Strike>& out_strikes)
{
    if (!reader.has("participants") && !reader.has("strikes")) {
        return;
    }
    const Json& participant_values = reader.get_groups("participants", participant_value_count);
    const Json& strike_values      = reader.get_groups("strikes",      strike_value_count);
    if (
        (participant_values.size() > (participant_value_count * static_cast<std::size_t>(max_battle_participant_count))) ||
        (strike_values     .size() > (strike_value_count      * static_cast<std::size_t>(max_strike_count)))
    ) {
        reader.fail();
    }
    for (std::size_t i = 0; reader.is_ok() && (i < participant_values.size()); i += participant_value_count) {
        out_participants.push_back(
            Battle_participant{
                .unit      = static_cast<unit_id_t>(reader.to_integer(participant_values[i], 0, std::numeric_limits<unit_id_t>::max())),
                .unit_type = static_cast<unit_t>(reader.to_integer(participant_values[i + 1], 0, int_max)),
                .side      = static_cast<Battle_side_index>(reader.to_integer(participant_values[i + 2], 0, static_cast<int>(Battle_side_index::defender))),
                .seen_by   = static_cast<uint32_t>(reader.to_integer(participant_values[i + 3], 0, std::numeric_limits<uint32_t>::max()))
            }
        );
    }
    const int last_participant = static_cast<int>(out_participants.size()) - 1;
    for (std::size_t i = 0; reader.is_ok() && (i < strike_values.size()); i += strike_value_count) {
        out_strikes.push_back(
            Strike{
                .striker = static_cast<int>(reader.to_integer(strike_values[i],     unseen_participant, last_participant)),
                .target  = static_cast<int>(reader.to_integer(strike_values[i + 1], 0,                  last_participant)),
                .damage  = static_cast<int>(reader.to_integer(strike_values[i + 2], unknown_damage,     int_max))
            }
        );
    }
}

} // namespace power_deluxe
