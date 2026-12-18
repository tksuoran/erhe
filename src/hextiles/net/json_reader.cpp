#include "json_reader.hpp"

#include <type_traits>

namespace hextiles {

// Counted before parsing, since the parser has no limit
auto is_too_deep(const std::string_view text) -> bool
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
            if (depth > max_message_depth) {
                return true;
            }
        } else if ((c == ']') || (c == '}')) {
            --depth;
        }
    }
    return false;
}

// Refuses overlong forms, surrogates and values above U+10FFFF
auto is_utf8(const std::string_view text) -> bool
{
    const auto is_byte_within = [text](const std::size_t index, const unsigned int min, const unsigned int max) -> bool {
        const unsigned int byte = (index < text.size()) ? static_cast<unsigned char>(text[index]) : 0u;
        return (byte >= min) && (byte <= max);
    };
    for (std::size_t i = 0; i < text.size();) {
        const unsigned int lead = static_cast<unsigned char>(text[i]);
        std::size_t        length{1};
        unsigned int       second_min{0x80u};
        unsigned int       second_max{0xbfu};
        if (lead >= 0x80u) {
            if ((lead < 0xc2u) || (lead > 0xf4u)) {
                return false;
            }
            length = (lead < 0xe0u) ? 2 : ((lead < 0xf0u) ? 3 : 4);
            switch (lead) {
                case 0xe0u: second_min = 0xa0u; break; // overlong below
                case 0xedu: second_max = 0x9fu; break; // surrogates above
                case 0xf0u: second_min = 0x90u; break; // overlong below
                case 0xf4u: second_max = 0x8fu; break; // above U+10FFFF
                default:                        break;
            }
            if (!is_byte_within(i + 1, second_min, second_max)) {
                return false;
            }
            for (std::size_t k = 2; k < length; ++k) {
                if (!is_byte_within(i + k, 0x80u, 0xbfu)) {
                    return false;
                }
            }
        }
        i += length;
    }
    return true;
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
            } else if constexpr (std::is_same_v<Command, Capture_command>) {
                return Json{{"name", "capture"}, {"unit", concrete_command.unit}, {"city_name", concrete_command.name}};
            } else if constexpr (std::is_same_v<Command, Rename_city_command>) {
                return Json{{"name", "rename_city"}, {"city", concrete_command.city}, {"city_name", concrete_command.name}};
            } else if constexpr (std::is_same_v<Command, Load_command>) {
                return Json{{"name", "load"}, {"carrier", concrete_command.carrier}, {"unit", concrete_command.unit}};
            } else if constexpr (std::is_same_v<Command, Unload_command>) {
                return Json{{"name", "unload"}, {"unit", concrete_command.unit}, {"target", to_json(concrete_command.target)}};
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
    if (name == "resign") {
        return Resign_command{};
    }
    reader.fail();
    return End_round_command{};
}

} // namespace hextiles
