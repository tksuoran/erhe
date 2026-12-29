#include "protocol.hpp"

#include "game_setup.hpp"
#include "json_reader.hpp"
#include "map.hpp"
#include "name_text.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <span>
#include <type_traits>
#include <utility>

namespace power_deluxe {

namespace {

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
    {Refusal_reason::bad_token,            "bad_token"},
    {Refusal_reason::replaced,             "replaced"},
    {Refusal_reason::game_ended,           "game_ended"},
    {Refusal_reason::no_seat,              "no_seat"}
}};

[[nodiscard]] auto to_text(const Json& json) -> std::string
{
    return json.dump(-1, ' ', false, Json::error_handler_t::replace);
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
        {"production_factor",     parameters.production_factor},
        {"max_turn_count",        parameters.max_turn_count},
        {"enemy_health",          static_cast<unsigned int>(parameters.enemy_health)}
    };
}

[[nodiscard]] auto read_parameters(Json_reader& parent, const Json& message) -> Public_parameters
{
    if (!parent.has("parameters")) {
        parent.fail();
        return {};
    }
    Json_reader reader{message["parameters"]};
    const Public_parameters parameters{
        .coastal_city_count    = reader.get_integer("coastal_city_count"),
        .land_city_count       = reader.get_integer("land_city_count"),
        .minimum_city_distance = reader.get_integer("minimum_city_distance"),
        .starting_city_count   = reader.get_integer("starting_city_count"),
        .protection_turn_count = reader.get_integer("protection_turn_count"),
        .starting_technology   = reader.get_integer("starting_technology"),
        .technology_factor     = reader.get_integer("technology_factor"),
        .production_factor     = reader.get_integer("production_factor"),
        .max_turn_count        = reader.get_integer("max_turn_count"),
        .enemy_health          = static_cast<Enemy_health>(reader.get_integer("enemy_health", 0, 1))
    };
    if (!reader.is_ok()) {
        parent.fail();
    }
    return parameters;
}

// Before the host has chosen a map there is no size and no parameter; those of a lobby need not fit together until the start
[[nodiscard]] auto has_valid_game(const Lobby_state& lobby) -> bool
{
    if ((lobby.map_width == 0) && (lobby.map_height == 0)) {
        return lobby.parameters == Public_parameters{};
    }
    return
        (lobby.map_width > 0) &&
        (lobby.map_height > 0) &&
        ((lobby.map_width * lobby.map_height) <= Map::max_tile_count) &&
        are_in_range(lobby.parameters);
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
        {"ammunition",          unit.ammunition},
        {"shots_fired",         unit.shots_fired},
        {"carrier",             unit.carrier},
        {"cargo_used",          unit.cargo_used},
        {"loading_count",       unit.loading_count},
        {"production",          unit.production},
        {"production_progress", unit.production_progress},
        {"pause_turns_left",    unit.pause_turns_left},
        {"name",                unit.name},
        {"mode",                static_cast<unsigned int>(unit.mode)},
        {"building",            static_cast<unsigned int>(unit.building)},
        {"build_turns_left",   unit.build_turns_left}
    };
}

[[nodiscard]] auto read_unit(Json_reader& reader) -> Unit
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
        .ammunition          = reader.get_integer ("ammunition"),
        .shots_fired         = reader.get_integer ("shots_fired"),
        .carrier             = reader.get_u32     ("carrier"),
        .cargo_used          = reader.get_integer ("cargo_used"),
        .loading_count       = reader.get_integer ("loading_count"),
        .production          = reader.get_integer ("production"),
        .production_progress = reader.get_integer ("production_progress"),
        .pause_turns_left    = reader.get_integer ("pause_turns_left"),
        .name                = reader.get_string  ("name"),
        .mode                = reader.get_unit_mode("mode"),
        .building            = reader.get_building("building"),
        .build_turns_left   = reader.get_integer ("build_turns_left")
    };
}

[[nodiscard]] auto to_json(const Enemy_unit& unit) -> Json
{
    Json json{
        {"id",       unit.id},
        {"player",   unit.player},
        {"type",     unit.type},
        {"location", to_json(unit.location)},
        {"mode",     static_cast<unsigned int>(unit.mode)}
    };
    if (unit.hit_points.has_value()) {
        json["hit_points"] = unit.hit_points.value();
    }
    return json;
}

[[nodiscard]] auto read_enemy_unit(Json_reader& reader) -> Enemy_unit
{
    return Enemy_unit{
        .id         = reader.get_u32("id"),
        .player     = reader.get_integer("player"),
        .type       = reader.get_integer("type"),
        .location   = reader.get_coordinate("location"),
        .mode       = reader.get_unit_mode("mode"),
        .hit_points = reader.has("hit_points") ? std::optional<int>{reader.get_integer("hit_points")} : std::nullopt
    };
}

[[nodiscard]] auto to_json(const City_name& city_name) -> Json
{
    return Json{{"location", to_json(city_name.location)}, {"name", city_name.name}};
}

[[nodiscard]] auto read_city_name(Json_reader& reader) -> City_name
{
    return City_name{.location = reader.get_coordinate("location"), .name = reader.get_string("name")};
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
    add_battle(json, event.participants, event.strikes);
    return json;
}

[[nodiscard]] auto read_event(Json_reader& reader) -> Known_event
{
    Known_event event{
        .type         = static_cast<Event_type >(reader.get_integer("type",  0, event_type_count - 1)),
        .cause        = static_cast<Event_cause>(reader.get_integer("cause", 0, event_cause_count - 1)),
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
    read_battle(reader, event.participants, event.strikes);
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
[[nodiscard]] auto read_list(Json_reader& parent, const char* const key, T (&read_item)(Json_reader&), const std::size_t max_count = std::numeric_limits<std::size_t>::max()) -> std::vector<T>
{
    std::vector<T> items;
    if (parent.get_array(key).size() > max_count) {
        parent.fail();
        return items;
    }
    for (const Json& json : parent.get_array(key)) {
        Json_reader reader{json};
        items.push_back(read_item(reader));
        if (!reader.is_ok()) {
            parent.fail();
            return {};
        }
    }
    return items;
}

[[nodiscard]] auto read_player_message(Json_reader& reader) -> Player_message
{
    Player_message message{
        .number   = reader.get_integer("number",   1),
        .sender   = reader.get_integer("sender",   0, max_player_count - 1),
        .receiver = reader.get_integer("receiver", no_player, max_player_count - 1),
        .turn     = reader.get_integer("turn",     0, highest_turn),
        .text     = reader.get_string("text")
    };
    if (!is_valid_player_message(message.text)) {
        reader.fail();
    }
    return message;
}

[[nodiscard]] auto read_view_update(Json_reader& reader) -> View_update
{
    View_update update;
    update.turn               = reader.get_integer("turn");
    update.current_player     = reader.get_integer("current_player");
    update.winner             = reader.get_integer("winner");
    update.technology         = reader.get_integer("technology");
    update.eliminated_players = reader.get_players("eliminated_players");
    const Json& counts = reader.get_groups("player_counts", 2);
    for (std::size_t i = 0; reader.is_ok() && (i < counts.size()); i += 2) {
        update.player_counts.push_back(
            Player_count{
                .cities = static_cast<int>(reader.to_integer(counts[i],     0, max_unit_count)),
                .units  = static_cast<int>(reader.to_integer(counts[i + 1], 0, max_unit_count))
            }
        );
    }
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
    update.city_names          = read_list(reader, "city_names", read_city_name);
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
        case Refusal_reason::bad_name:             return "The name cannot be used";
        case Refusal_reason::name_taken:           return "Another player has the same name";
        case Refusal_reason::game_full:            return "The game has no free place";
        case Refusal_reason::game_running:         return "The game has started already";
        case Refusal_reason::already_joined:       return "The player has joined already";
        case Refusal_reason::not_joined:           return "The player has not joined";
        case Refusal_reason::game_not_running:     return "The game has not started";
        case Refusal_reason::too_many_connections: return "Too many others are connecting";
        case Refusal_reason::too_many_messages:    return "Too many messages were sent at once";
        case Refusal_reason::join_timeout:         return "The player did not join in time";
        case Refusal_reason::bad_token:            return "The host has no place for you in its game";
        case Refusal_reason::replaced:             return "You came back to the game from another program";
        case Refusal_reason::game_ended:           return "The host has closed the game";
        case Refusal_reason::no_seat:              return "The game goes on with its old players, and no free place has this name";
        default:                                   return "?";
    }
}

auto c_str(const Message_result result) -> const char*
{
    switch (result) {
        case Message_result::ok:           return "OK";
        case Message_result::bad_text:     return "A message has 1 to 200 characters and no line breaks";
        case Message_result::bad_receiver: return "There is no such other player";
        case Message_result::turn_limit:   return "You have sent 10 messages in this turn; wait for the next one";
        case Message_result::game_limit:   return "You have sent 1000 messages in this game, which is the most";
        default:                           return "?";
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
            {"kind",            static_cast<unsigned int>(message.kind)},
            {"style",           message.style},
            {"style_display",   static_cast<unsigned int>(message.style_display)}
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

auto encode(const Send_message_message& message) -> std::string
{
    return to_text(Json{{"type", "send_message"}, {"request", message.request}, {"receiver", message.receiver}, {"text", message.text}});
}

auto encode(const Player_messages_message& message) -> std::string
{
    Json messages = Json::array();
    for (const Player_message& entry : message.messages) {
        messages.push_back(Json{{"number", entry.number}, {"sender", entry.sender}, {"receiver", entry.receiver}, {"turn", entry.turn}, {"text", entry.text}});
    }
    return to_text(Json{{"type", "messages"}, {"messages", std::move(messages)}});
}

auto encode(const Message_result_message& message) -> std::string
{
    return to_text(Json{{"type", "message_result"}, {"request", message.request}, {"result", static_cast<unsigned int>(message.result)}});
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

auto encode(const Definitions_message& message) -> std::string
{
    return to_text(Json{{"type", "definitions"}, {"definition_hash", message.definition_hash}, {"definitions", to_json(std::span<const Definition_text>{message.texts})}});
}

auto encode(const Welcome_message& message) -> std::string
{
    return to_text(Json{{"type", "welcome"}, {"version", protocol_version}, {"token", message.token}});
}

auto encode(const Lobby_message& message) -> std::string
{
    Json seat_states = Json::array();
    for (const Seat_state state : message.lobby.seat_states) {
        seat_states.push_back(static_cast<unsigned int>(state));
    }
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
            {"parameters",       to_json(message.lobby.parameters)},
            {"seat_states",      std::move(seat_states)},
            {"turn",             message.lobby.turn},
            {"player_styles",    message.lobby.player_styles}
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
    Json counts = Json::array();
    for (const Player_count& count : update.player_counts) {
        counts.push_back(count.cities);
        counts.push_back(count.units);
    }
    return to_text(
        Json{
            {"type",                "view"},
            {"turn",                update.turn},
            {"current_player",      update.current_player},
            {"winner",              update.winner},
            {"technology",          update.technology},
            {"eliminated_players",  update.eliminated_players},
            {"player_counts",       std::move(counts)},
            {"terrain",             std::move(terrain)},
            {"shown",               to_json(update.shown)},
            {"hidden",              to_json(update.hidden)},
            {"own_units",           list_to_json(update.own_units)},
            {"removed_own_units",   update.removed_own_units},
            {"enemy_units",         list_to_json(update.enemy_units)},
            {"removed_enemy_units", update.removed_enemy_units},
            {"city_names",          list_to_json(update.city_names)},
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
    Json json{{"type", "refusal"}, {"version", protocol_version}, {"reason", name}};
    if (!message.free_names.empty()) {
        json["free_names"] = message.free_names;
    }
    return to_text(json);
}

auto decode_client_message(const std::string_view text) -> std::optional<Client_message>
{
    const Json        json = parse(text);
    Json_reader            reader{json};
    const std::string type = reader.get_string("type");
    if (type == "join") {
        Join_message message{.version = reader.get_integer("version", 0)};
        if (message.version == protocol_version) {
            message.definition_hash = reader.get_u64("definition_hash");
            message.name            = reader.get_string("name");
            message.kind            = static_cast<Seat_kind>(reader.get_integer("kind", 0, static_cast<int>(Seat_kind::bot)));
            message.style           = reader.get_style("style");
            message.style_display   = reader.get_style_display("style_display");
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
    if (type == "send_message") {
        Send_message_message message{.request = reader.get_u32("request"), .receiver = reader.get_integer("receiver"), .text = reader.get_string("text")};
        return reader.is_ok() ? std::optional<Client_message>{std::move(message)} : std::nullopt;
    }
    if (type == "alive") {
        return Alive_message{};
    }
    if (type == "command") {
        const uint32_t request = reader.get_u32("request");
        if (!reader.has("command")) {
            return std::nullopt;
        }
        Json_reader       command_reader{json["command"]};
        Game_command command = read_command(command_reader);
        const bool   is_ok   = reader.is_ok() && command_reader.is_ok();
        return is_ok ? std::optional<Client_message>{Command_message{.request = request, .command = std::move(command)}} : std::nullopt;
    }
    return std::nullopt;
}

auto decode_host_message(const std::string_view text) -> std::optional<Host_message>
{
    const Json        json = parse(text);
    Json_reader            reader{json};
    const std::string type = reader.get_string("type");
    Host_message      message;
    if (type == "definitions") {
        Definitions_message definitions;
        definitions.definition_hash = reader.get_u64("definition_hash");
        definitions.texts           = read_definition_texts(reader, "definitions");
        message = std::move(definitions);
    } else if (type == "welcome") {
        Welcome_message welcome{.token = reader.get_string("token")};
        if (!is_valid_token(welcome.token)) {
            return std::nullopt;
        }
        message = std::move(welcome);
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
        lobby_message.lobby.turn             = reader.get_integer("turn", 0, highest_turn);
        if (!has_valid_game(lobby_message.lobby)) {
            return std::nullopt;
        }
        const Json& seat_states = reader.get_array("seat_states");
        if (!seat_states.empty() && (seat_states.size() != lobby_message.lobby.player_names.size())) {
            return std::nullopt;
        }
        for (const Json& state : seat_states) {
            lobby_message.lobby.seat_states.push_back(static_cast<Seat_state>(reader.to_integer(state, 0, static_cast<int>(Seat_state::dropped))));
        }
        lobby_message.lobby.player_styles = reader.get_strings("player_styles", max_player_count);
        const std::vector<std::string>& styles = lobby_message.lobby.player_styles;
        if ((!styles.empty() && (styles.size() != lobby_message.lobby.player_names.size())) || !std::all_of(styles.begin(), styles.end(), is_valid_style)) {
            return std::nullopt;
        }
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
        const bool is_map_size = (start_message.map_width * start_message.map_height) <= Map::max_tile_count; // at most 25600 * 25600
        if (!is_map_size || !are_valid(start_message.parameters)) {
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
            .result  = static_cast<Command_result>(reader.get_integer("result", 0, static_cast<int>(Command_result::bad_pause_length)))
        };
    } else if (type == "messages") {
        message = Player_messages_message{.messages = read_list(reader, "messages", read_player_message, max_resent_messages)};
    } else if (type == "message_result") {
        message = Message_result_message{
            .request = reader.get_u32("request"),
            .result  = static_cast<Message_result>(reader.get_integer("result", 0, static_cast<int>(Message_result::game_limit)))
        };
    } else if (type == "refusal") {
        const std::string name = reader.get_string("reason");
        Refusal_message   refusal;
        for (const Refusal_name& refusal_name : refusal_names) {
            if (name == refusal_name.name) {
                refusal.reason = refusal_name.reason;
            }
        }
        if (reader.has("free_names")) {
            refusal.free_names = reader.get_player_names("free_names");
        }
        message = std::move(refusal);
    } else {
        return std::nullopt;
    }
    return reader.is_ok() ? std::optional<Host_message>{std::move(message)} : std::nullopt;
}

auto get_color_name(const int player) -> const char*
{
    constexpr std::array<const char*, max_player_count> names{"White", "Yellow", "Blue", "Red"};
    return ((player >= 0) && (player < max_player_count)) ? names[static_cast<std::size_t>(player)] : "?";
}

auto is_valid_player_name(const std::string_view name) -> bool
{
    if (name.empty() || (name.size() > static_cast<std::size_t>(max_name_length)) || (name.front() == ' ') || (name.back() == ' ')) {
        return false;
    }
    return !has_control_character(name) && is_utf8(name);
}

auto is_valid_token(const std::string_view token) -> bool
{
    return (token.size() == token_length) && std::all_of(token.begin(), token.end(), [](const char c) -> bool { return ((c >= '0') && (c <= '9')) || ((c >= 'a') && (c <= 'f')); });
}

auto is_valid_style(const std::string_view style) -> bool
{
    return (style.size() <= max_style_length) && std::all_of(style.begin(), style.end(), [](const char c) -> bool { return ((c >= 'a') && (c <= 'z')) || (c == '_'); });
}

auto is_valid_note(const std::string_view text) -> bool
{
    const bool has_other_control_character = std::any_of(
        text.begin(),
        text.end(),
        [](const char c) -> bool { return ((static_cast<unsigned char>(c) < 0x20u) && (c != '\n')) || (c == 0x7f); }
    );
    return !text.empty() && (text.size() <= max_note_length) && !has_other_control_character && is_utf8(text);
}

} // namespace power_deluxe
