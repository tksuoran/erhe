#include "protocol.hpp"

#include "map.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <span>
#include <type_traits>
#include <utility>

namespace hextiles {

namespace {

using Json = nlohmann::json;

constexpr int int_min = std::numeric_limits<int>::min();
constexpr int int_max = std::numeric_limits<int>::max();

class Refusal_name
{
public:
    Refusal_reason reason;
    const char*    name;
};

constexpr std::array<Refusal_name, 16> refusal_names{{
    {Refusal_reason::bad_message,          "bad_message"},
    {Refusal_reason::wrong_version,        "wrong_version"},
    {Refusal_reason::bad_name,             "bad_name"},
    {Refusal_reason::name_taken,           "name_taken"},
    {Refusal_reason::game_full,            "game_full"},
    {Refusal_reason::game_running,         "game_running"},
    {Refusal_reason::already_joined,       "already_joined"},
    {Refusal_reason::not_joined,           "not_joined"},
    {Refusal_reason::game_not_running,     "game_not_running"},
    {Refusal_reason::too_many_connections, "too_many_connections"},
    {Refusal_reason::too_many_messages,    "too_many_messages"},
    {Refusal_reason::join_timeout,         "join_timeout"},
    {Refusal_reason::wrong_definitions,    "wrong_definitions"},
    {Refusal_reason::bad_token,            "bad_token"},
    {Refusal_reason::replaced,             "replaced"},
    {Refusal_reason::game_ended,           "game_ended"}
}};

[[nodiscard]] auto to_text(const Json& json) -> std::string
{
    return json.dump(-1, ' ', false, Json::error_handler_t::replace);
}

// Counted before parsing, since the parser has no limit
[[nodiscard]] auto is_too_deep(const std::string_view text) -> bool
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
[[nodiscard]] auto is_utf8(const std::string_view text) -> bool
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

[[nodiscard]] auto parse(const std::string_view text) -> Json
{
    if (is_too_deep(text)) {
        return Json(Json::value_t::discarded); // braces would make an array
    }
    return Json::parse(text.begin(), text.end(), nullptr, false);
}

// Reads the fields of an untrusted object. After the first bad field everything reads as 0 or empty.
class Reader
{
public:
    explicit Reader(const Json& json)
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

[[nodiscard]] auto to_json(const Tile_coordinate position) -> Json
{
    return Json::array({position.x, position.y});
}

[[nodiscard]] auto to_json(const std::vector<Tile_coordinate>& positions) -> Json
{
    Json json = Json::array();
    for (const Tile_coordinate position : positions) {
        json.push_back(position.x);
        json.push_back(position.y);
    }
    return json;
}

[[nodiscard]] auto to_json(const std::vector<Seat_kind>& kinds) -> Json
{
    Json json = Json::array();
    for (const Seat_kind kind : kinds) {
        json.push_back(static_cast<unsigned int>(kind));
    }
    return json;
}

[[nodiscard]] auto to_json(const Public_parameters& parameters) -> Json
{
    return Json{
        {"coastal_city_count",    parameters.coastal_city_count},
        {"land_city_count",       parameters.land_city_count},
        {"minimum_city_distance", parameters.minimum_city_distance},
        {"starting_city_count",   parameters.starting_city_count},
        {"protection_turn_count", parameters.protection_turn_count},
        {"starting_technology",   parameters.starting_technology},
        {"technology_factor",     parameters.technology_factor},
        {"production_factor",     parameters.production_factor}
    };
}

[[nodiscard]] auto read_parameters(Reader& parent, const Json& message) -> Public_parameters
{
    if (!parent.has("parameters")) {
        parent.fail();
        return {};
    }
    Reader reader{message["parameters"]};
    const Public_parameters parameters{
        .coastal_city_count    = reader.get_integer("coastal_city_count"),
        .land_city_count       = reader.get_integer("land_city_count"),
        .minimum_city_distance = reader.get_integer("minimum_city_distance"),
        .starting_city_count   = reader.get_integer("starting_city_count"),
        .protection_turn_count = reader.get_integer("protection_turn_count"),
        .starting_technology   = reader.get_integer("starting_technology"),
        .technology_factor     = reader.get_integer("technology_factor"),
        .production_factor     = reader.get_integer("production_factor")
    };
    if (!reader.is_ok()) {
        parent.fail();
    }
    return parameters;
}

[[nodiscard]] auto to_json(const Unit& unit) -> Json
{
    return Json{
        {"id",                  unit.id},
        {"player",              unit.player},
        {"type",                unit.type},
        {"location",            to_json(unit.location)},
        {"experience",          unit.experience},
        {"hit_points",          unit.hit_points},
        {"terrain_defense",     unit.terrain_defense},
        {"fuel",                unit.fuel},
        {"move_points",         unit.move_points},
        {"moved",               unit.moved},
        {"carrier",             unit.carrier},
        {"cargo_used",          unit.cargo_used},
        {"loading_count",       unit.loading_count},
        {"production",          unit.production},
        {"production_progress", unit.production_progress},
        {"name",                unit.name}
    };
}

[[nodiscard]] auto read_unit(Reader& reader) -> Unit
{
    return Unit{
        .id                  = reader.get_u32     ("id"),
        .player              = reader.get_integer ("player"),
        .type                = reader.get_integer ("type"),
        .location            = reader.get_coordinate("location"),
        .experience          = reader.get_integer ("experience"),
        .hit_points          = reader.get_integer ("hit_points"),
        .terrain_defense     = reader.get_integer ("terrain_defense"),
        .fuel                = reader.get_integer ("fuel"),
        .move_points         = reader.get_integer ("move_points"),
        .moved               = reader.get_boolean ("moved"),
        .carrier             = reader.get_u32     ("carrier"),
        .cargo_used          = reader.get_integer ("cargo_used"),
        .loading_count       = reader.get_integer ("loading_count"),
        .production          = reader.get_integer ("production"),
        .production_progress = reader.get_integer ("production_progress"),
        .name                = reader.get_string  ("name")
    };
}

[[nodiscard]] auto to_json(const Enemy_unit& unit) -> Json
{
    return Json{
        {"id",       unit.id},
        {"player",   unit.player},
        {"type",     unit.type},
        {"location", to_json(unit.location)}
    };
}

[[nodiscard]] auto read_enemy_unit(Reader& reader) -> Enemy_unit
{
    return Enemy_unit{
        .id       = reader.get_u32("id"),
        .player   = reader.get_integer("player"),
        .type     = reader.get_integer("type"),
        .location = reader.get_coordinate("location")
    };
}

[[nodiscard]] auto to_json(const Known_event& event) -> Json
{
    Json json{
        {"type",         static_cast<unsigned int>(event.type)},
        {"cause",        static_cast<unsigned int>(event.cause)},
        {"player",       event.player},
        {"other_player", event.other_player},
        {"unit",         event.unit},
        {"unit_type",    event.unit_type},
        {"amount",       event.amount}
    };
    if (event.location.has_value()) {
        json["location"] = to_json(event.location.value());
    }
    if (event.other_location.has_value()) {
        json["other_location"] = to_json(event.other_location.value());
    }
    return json;
}

[[nodiscard]] auto read_event(Reader& reader) -> Known_event
{
    Known_event event{
        .type         = static_cast<Event_type >(reader.get_integer("type",  0, static_cast<int>(Event_type::game_won))),
        .cause        = static_cast<Event_cause>(reader.get_integer("cause", 0, static_cast<int>(Event_cause::resigned))),
        .player       = reader.get_integer("player"),
        .other_player = reader.get_integer("other_player"),
        .unit         = reader.get_u32("unit"),
        .unit_type    = reader.get_integer("unit_type"),
        .amount       = reader.get_integer("amount")
    };
    if (reader.has("location")) {
        event.location = reader.get_coordinate("location");
    }
    if (reader.has("other_location")) {
        event.other_location = reader.get_coordinate("other_location");
    }
    return event;
}

template <typename T>
[[nodiscard]] auto list_to_json(const std::vector<T>& items) -> Json
{
    Json json = Json::array();
    for (const T& item : items) {
        json.push_back(to_json(item));
    }
    return json;
}

template <typename T>
[[nodiscard]] auto read_list(Reader& parent, const char* const key, T (&read_item)(Reader&)) -> std::vector<T>
{
    std::vector<T> items;
    for (const Json& json : parent.get_array(key)) {
        Reader reader{json};
        items.push_back(read_item(reader));
        if (!reader.is_ok()) {
            parent.fail();
            return {};
        }
    }
    return items;
}

[[nodiscard]] auto to_json(const Game_command& command) -> Json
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

[[nodiscard]] auto read_command(Reader& reader) -> Game_command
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

[[nodiscard]] auto read_view_update(Reader& reader) -> View_update
{
    View_update update;
    update.turn               = reader.get_integer("turn");
    update.round              = reader.get_integer("round");
    update.current_player     = reader.get_integer("current_player");
    update.winner             = reader.get_integer("winner");
    update.technology         = reader.get_integer("technology");
    update.eliminated_players = reader.get_players("eliminated_players");
    const Json& terrain = reader.get_groups("terrain", 3);
    for (std::size_t i = 0; reader.is_ok() && (i < terrain.size()); i += 3) {
        update.terrain.push_back(
            Terrain_change{
                .position     = reader.to_coordinate(terrain[i], terrain[i + 1]),
                .terrain_tile = static_cast<terrain_tile_t>(reader.to_integer(terrain[i + 2], 0, std::numeric_limits<terrain_tile_t>::max()))
            }
        );
    }
    update.shown               = reader.get_coordinates("shown");
    update.hidden              = reader.get_coordinates("hidden");
    update.own_units           = read_list(reader, "own_units", read_unit);
    update.removed_own_units   = reader.get_ids("removed_own_units");
    update.enemy_units         = read_list(reader, "enemy_units", read_enemy_unit);
    update.removed_enemy_units = reader.get_ids("removed_enemy_units");
    update.events              = read_list(reader, "events", read_event);
    return update;
}

}

auto c_str(const Refusal_reason reason) -> const char*
{
    switch (reason) {
        case Refusal_reason::unknown:              return "The host refused the connection";
        case Refusal_reason::bad_message:          return "The host did not understand a message";
        case Refusal_reason::wrong_version:        return "The host has another version of the game";
        case Refusal_reason::bad_name:             return "The name can not be used";
        case Refusal_reason::name_taken:           return "Another player has the same name";
        case Refusal_reason::game_full:            return "The game has no free place";
        case Refusal_reason::game_running:         return "The game has started already";
        case Refusal_reason::already_joined:       return "The player has joined already";
        case Refusal_reason::not_joined:           return "The player has not joined";
        case Refusal_reason::game_not_running:     return "The game has not started";
        case Refusal_reason::too_many_connections: return "Too many others are connecting";
        case Refusal_reason::too_many_messages:    return "Too many messages were sent at once";
        case Refusal_reason::join_timeout:         return "The player did not join in time";
        case Refusal_reason::wrong_definitions:    return "The host has other unit or terrain definitions";
        case Refusal_reason::bad_token:            return "The host has no place for you in its game";
        case Refusal_reason::replaced:             return "You came back to the game from another program";
        case Refusal_reason::game_ended:           return "The host has closed the game";
        default:                                   return "?";
    }
}

auto encode(const Join_message& message) -> std::string
{
    return to_text(
        Json{
            {"type",            "join"},
            {"version",         message.version},
            {"definition_hash", message.definition_hash},
            {"name",            message.name},
            {"kind",            static_cast<unsigned int>(message.kind)}
        }
    );
}

auto encode(const Rejoin_message& message) -> std::string
{
    return to_text(Json{{"type", "rejoin"}, {"version", message.version}, {"definition_hash", message.definition_hash}, {"token", message.token}});
}

auto encode(const Note_message& message) -> std::string
{
    return to_text(Json{{"type", "note"}, {"text", message.text}});
}

auto encode(const Alive_message&) -> std::string
{
    return to_text(Json::object({{"type", "alive"}}));
}

auto encode(const Away_message& message) -> std::string
{
    return to_text(Json{{"type", "away"}, {"away_players", message.away_players}});
}

auto encode(const Turn_limit_message& message) -> std::string
{
    return to_text(Json{{"type", "turn_limit"}, {"seconds_left", message.seconds_left}});
}

auto encode(const Command_message& message) -> std::string
{
    return to_text(Json{{"type", "command"}, {"request", message.request}, {"command", to_json(message.command)}});
}

auto encode(const Welcome_message& message) -> std::string
{
    return to_text(Json{{"type", "welcome"}, {"version", protocol_version}, {"token", message.token}});
}

auto encode(const Lobby_message& message) -> std::string
{
    return to_text(
        Json{
            {"type",             "lobby"},
            {"player",           message.player},
            {"player_names",     message.lobby.player_names},
            {"player_kinds",     to_json(message.lobby.player_kinds)},
            {"host_role",        static_cast<unsigned int>(message.lobby.host_role)},
            {"max_player_count", message.lobby.max_player_count},
            {"map_width",        message.lobby.map_width},
            {"map_height",       message.lobby.map_height},
            {"parameters",       to_json(message.lobby.parameters)}
        }
    );
}

auto encode(const Game_start_message& message) -> std::string
{
    return to_text(
        Json{
            {"type",         "game_start"},
            {"player",       message.player},
            {"player_names", message.player_names},
            {"player_kinds", to_json(message.player_kinds)},
            {"host_role",    static_cast<unsigned int>(message.host_role)},
            {"map_width",    message.map_width},
            {"map_height",   message.map_height},
            {"parameters",   to_json(message.parameters)}
        }
    );
}

auto encode(const View_update& update) -> std::string
{
    Json terrain = Json::array();
    for (const Terrain_change& change : update.terrain) {
        terrain.push_back(change.position.x);
        terrain.push_back(change.position.y);
        terrain.push_back(change.terrain_tile);
    }
    return to_text(
        Json{
            {"type",                "view"},
            {"turn",                update.turn},
            {"round",               update.round},
            {"current_player",      update.current_player},
            {"winner",              update.winner},
            {"technology",          update.technology},
            {"eliminated_players",  update.eliminated_players},
            {"terrain",             std::move(terrain)},
            {"shown",               to_json(update.shown)},
            {"hidden",              to_json(update.hidden)},
            {"own_units",           list_to_json(update.own_units)},
            {"removed_own_units",   update.removed_own_units},
            {"enemy_units",         list_to_json(update.enemy_units)},
            {"removed_enemy_units", update.removed_enemy_units},
            {"events",              list_to_json(update.events)}
        }
    );
}

auto encode(const Result_message& message) -> std::string
{
    return to_text(Json{{"type", "result"}, {"request", message.request}, {"result", static_cast<unsigned int>(message.result)}});
}

auto encode(const Refusal_message& message) -> std::string
{
    const char* name = "unknown";
    for (const Refusal_name& refusal_name : refusal_names) {
        if (refusal_name.reason == message.reason) {
            name = refusal_name.name;
        }
    }
    return to_text(Json{{"type", "refusal"}, {"version", protocol_version}, {"reason", name}});
}

auto decode_client_message(const std::string_view text) -> std::optional<Client_message>
{
    const Json        json = parse(text);
    Reader            reader{json};
    const std::string type = reader.get_string("type");
    if (type == "join") {
        Join_message message{.version = reader.get_integer("version", 0)};
        if (message.version == protocol_version) {
            message.definition_hash = reader.get_u64("definition_hash");
            message.name            = reader.get_string("name");
            message.kind            = static_cast<Seat_kind>(reader.get_integer("kind", 0, static_cast<int>(Seat_kind::bot)));
        }
        return reader.is_ok() ? std::optional<Client_message>{std::move(message)} : std::nullopt;
    }
    if (type == "rejoin") {
        Rejoin_message message{.version = reader.get_integer("version", 0)};
        if (message.version == protocol_version) {
            message.definition_hash = reader.get_u64("definition_hash");
            message.token           = reader.get_string("token");
        }
        return reader.is_ok() ? std::optional<Client_message>{std::move(message)} : std::nullopt;
    }
    if (type == "note") {
        Note_message message{.text = reader.get_string("text")};
        const bool   is_ok = reader.is_ok() && is_valid_note(message.text);
        return is_ok ? std::optional<Client_message>{std::move(message)} : std::nullopt;
    }
    if (type == "alive") {
        return Alive_message{};
    }
    if (type == "command") {
        const uint32_t request = reader.get_u32("request");
        if (!reader.has("command")) {
            return std::nullopt;
        }
        Reader       command_reader{json["command"]};
        Game_command command = read_command(command_reader);
        const bool   is_ok   = reader.is_ok() && command_reader.is_ok();
        return is_ok ? std::optional<Client_message>{Command_message{.request = request, .command = std::move(command)}} : std::nullopt;
    }
    return std::nullopt;
}

auto decode_host_message(const std::string_view text) -> std::optional<Host_message>
{
    const Json        json = parse(text);
    Reader            reader{json};
    const std::string type = reader.get_string("type");
    Host_message      message;
    if (type == "welcome") {
        message = Welcome_message{.token = reader.get_string("token")};
    } else if (type == "lobby") {
        Lobby_message lobby_message;
        lobby_message.lobby.player_names     = reader.get_player_names("player_names");
        lobby_message.lobby.player_kinds     = reader.get_player_kinds("player_kinds", lobby_message.lobby.player_names.size());
        lobby_message.lobby.host_role        = reader.get_host_role("host_role");
        lobby_message.lobby.max_player_count = reader.get_integer("max_player_count", 0, max_player_count);
        lobby_message.lobby.map_width        = reader.get_integer("map_width",  0, Map::max_tile_count);
        lobby_message.lobby.map_height       = reader.get_integer("map_height", 0, Map::max_tile_count);
        lobby_message.lobby.parameters       = read_parameters(reader, json);
        lobby_message.player                 = reader.get_integer("player", 0, static_cast<int>(lobby_message.lobby.player_names.size()) - 1);
        message = std::move(lobby_message);
    } else if (type == "game_start") {
        Game_start_message start_message;
        start_message.player_names = reader.get_player_names("player_names");
        start_message.player_kinds = reader.get_player_kinds("player_kinds", start_message.player_names.size());
        start_message.host_role    = reader.get_host_role("host_role");
        start_message.map_width    = reader.get_integer("map_width",  1, Map::max_tile_count);
        start_message.map_height   = reader.get_integer("map_height", 1, Map::max_tile_count);
        start_message.parameters   = read_parameters(reader, json);
        start_message.player       = reader.get_integer("player", 0, static_cast<int>(start_message.player_names.size()) - 1);
        if ((start_message.map_width * start_message.map_height) > Map::max_tile_count) { // at most 25600 * 25600
            return std::nullopt;
        }
        message = std::move(start_message);
    } else if (type == "view") {
        message = View_message{.update = read_view_update(reader)};
    } else if (type == "away") {
        message = Away_message{.away_players = reader.get_players("away_players")};
    } else if (type == "turn_limit") {
        message = Turn_limit_message{.seconds_left = reader.get_integer("seconds_left", no_turn_limit, max_turn_limit_seconds)};
    } else if (type == "alive") {
        message = Alive_message{};
    } else if (type == "result") {
        message = Result_message{
            .request = reader.get_u32("request"),
            .result  = static_cast<Command_result>(reader.get_integer("result", 0, static_cast<int>(Command_result::game_over)))
        };
    } else if (type == "refusal") {
        const std::string name = reader.get_string("reason");
        Refusal_message   refusal;
        for (const Refusal_name& refusal_name : refusal_names) {
            if (name == refusal_name.name) {
                refusal.reason = refusal_name.reason;
            }
        }
        message = refusal;
    } else {
        return std::nullopt;
    }
    return reader.is_ok() ? std::optional<Host_message>{std::move(message)} : std::nullopt;
}

auto is_valid_player_name(const std::string_view name) -> bool
{
    if (name.empty() || (name.size() > static_cast<std::size_t>(max_name_length)) || (name.front() == ' ') || (name.back() == ' ')) {
        return false;
    }
    const bool has_control_character = std::any_of(
        name.begin(),
        name.end(),
        [](const char c) -> bool { return (static_cast<unsigned char>(c) < 0x20u) || (c == 0x7f); }
    );
    return !has_control_character && is_utf8(name);
}

auto is_valid_note(const std::string_view text) -> bool
{
    const bool has_control_character = std::any_of(
        text.begin(),
        text.end(),
        [](const char c) -> bool { return ((static_cast<unsigned char>(c) < 0x20u) && (c != '\n')) || (c == 0x7f); }
    );
    return !text.empty() && (text.size() <= max_note_length) && !has_control_character && is_utf8(text);
}

} // namespace hextiles
