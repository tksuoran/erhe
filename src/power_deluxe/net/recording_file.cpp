#include "recording_file.hpp"

#include "definition_hash.hpp"
#include "game_rules.hpp"
#include "game_setup.hpp"
#include "json_reader.hpp"
#include "map.hpp"
#include "name_text.hpp"
#include "player_view.hpp"
#include "protocol.hpp"
#include "session_log.hpp"

#include "erhe_file/file.hpp"

#include <fmt/format.h>

#if defined(_WIN32)
#   include <windows.h>
#else
#   include <cerrno>
#   include <fcntl.h>
#   include <sys/file.h>
#   include <sys/stat.h>
#   include <unistd.h>
#endif

#include <algorithm>
#include <chrono>
#include <ctime>
#include <system_error>

namespace power_deluxe {

namespace {

constexpr std::size_t   summary_tail_size = 192 * 1024; // the list reads this much of the end of a file, and more while it has notes and messages only
constexpr std::uint64_t max_notes_size    = 32 * 1024 * 1024; // of all players, with the escaped characters of JSON
constexpr std::size_t   read_chunk_size   = 64 * 1024;
constexpr int           max_parameter     = 1000;
constexpr std::int64_t  max_started       = 4102444800; // year 2100

enum class Open_result : unsigned int {
    ok = 0,
    exists,
    locked,
    failed
};

enum class Lock_kind : unsigned char
{
    shared,
    exclusive
};

// A file of the operating system with the lock that tells that a game is being written
class Native_file
{
public:
    Native_file() = default;
    ~Native_file() noexcept { close(); }
    Native_file(const Native_file&) = delete;
    auto operator=(const Native_file&) -> Native_file& = delete;

    // A new file readable by the user only, with an exclusive lock; the lock is gone when the process is
    [[nodiscard]] auto create_locked(const std::filesystem::path& path, std::string& out_error) -> Open_result
    {
#if defined(_WIN32)
        m_handle = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (m_handle == INVALID_HANDLE_VALUE) {
            const DWORD error = GetLastError();
            out_error = std::system_category().message(static_cast<int>(error));
            return ((error == ERROR_FILE_EXISTS) || (error == ERROR_ALREADY_EXISTS)) ? Open_result::exists : Open_result::failed;
        }
        if (!lock(Lock_kind::exclusive)) {
            out_error = "the new file could not be locked";
            close();
            return Open_result::failed;
        }
#else
        m_fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, S_IRUSR | S_IWUSR);
        if (m_fd < 0) {
            const int error = errno;
            out_error = std::generic_category().message(error);
            return (error == EEXIST) ? Open_result::exists : Open_result::failed;
        }
        if (!lock(Lock_kind::exclusive)) {
            out_error = "the new file could not be locked";
            close();
            return Open_result::failed;
        }
#endif
        return Open_result::ok;
    }

    // For reading, with a shared lock that a writer's exclusive lock refuses
    [[nodiscard]] auto open_shared(const std::filesystem::path& path, std::string& out_error) -> Open_result
    {
#if defined(_WIN32)
        m_handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (m_handle == INVALID_HANDLE_VALUE) {
            out_error = std::system_category().message(static_cast<int>(GetLastError()));
            return Open_result::failed;
        }
#else
        m_fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (m_fd < 0) {
            out_error = std::generic_category().message(errno);
            return Open_result::failed;
        }
#endif
        if (!lock(Lock_kind::shared)) {
            close();
            return Open_result::locked;
        }
        return Open_result::ok;
    }

    [[nodiscard]] auto write_all(const std::string_view bytes, std::string& out_error) -> bool
    {
        std::size_t done = 0;
        while (done < bytes.size()) {
#if defined(_WIN32)
            DWORD written = 0;
            if (!WriteFile(m_handle, bytes.data() + done, static_cast<DWORD>(std::min<std::size_t>(bytes.size() - done, 1u << 20)), &written, nullptr)) {
                out_error = std::system_category().message(static_cast<int>(GetLastError()));
                return false;
            }
            done += written;
#else
            const ssize_t written = ::write(m_fd, bytes.data() + done, bytes.size() - done);
            if (written < 0) {
                if (errno == EINTR) {
                    continue;
                }
                out_error = std::generic_category().message(errno);
                return false;
            }
            done += static_cast<std::size_t>(written);
#endif
        }
        return true;
    }

    // Up to size bytes; fewer at the end of the file; false when the system fails
    [[nodiscard]] auto read(char* const buffer, const std::size_t size, std::size_t& out_count) -> bool
    {
        out_count = 0;
        while (out_count < size) {
#if defined(_WIN32)
            DWORD count = 0;
            if (!ReadFile(m_handle, buffer + out_count, static_cast<DWORD>(std::min<std::size_t>(size - out_count, 1u << 20)), &count, nullptr)) {
                return false;
            }
#else
            const ssize_t count = ::read(m_fd, buffer + out_count, size - out_count);
            if (count < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return false;
            }
#endif
            if (count == 0) {
                break;
            }
            out_count += static_cast<std::size_t>(count);
        }
        return true;
    }

    [[nodiscard]] auto get_size() const -> std::uint64_t
    {
#if defined(_WIN32)
        LARGE_INTEGER size{};
        return GetFileSizeEx(m_handle, &size) ? static_cast<std::uint64_t>(size.QuadPart) : 0u;
#else
        struct stat status{};
        return (::fstat(m_fd, &status) == 0) ? static_cast<std::uint64_t>(status.st_size) : 0u;
#endif
    }

    [[nodiscard]] auto seek(const std::uint64_t offset) -> bool
    {
#if defined(_WIN32)
        LARGE_INTEGER position{};
        position.QuadPart = static_cast<LONGLONG>(offset);
        return SetFilePointerEx(m_handle, position, nullptr, FILE_BEGIN) != 0;
#else
        return ::lseek(m_fd, static_cast<off_t>(offset), SEEK_SET) >= 0;
#endif
    }

    void close() noexcept
    {
#if defined(_WIN32)
        if (m_handle != INVALID_HANDLE_VALUE) {
            CloseHandle(m_handle);
            m_handle = INVALID_HANDLE_VALUE;
        }
#else
        if (m_fd >= 0) {
            ::close(m_fd);
            m_fd = -1;
        }
#endif
    }

private:
    [[nodiscard]] auto lock(const Lock_kind kind) -> bool
    {
        const bool is_exclusive = kind == Lock_kind::exclusive;
#if defined(_WIN32)
        // A lock of Windows blocks reads of its range: one byte that no file reaches makes it a sign only, as flock() is
        OVERLAPPED overlapped{};
        overlapped.OffsetHigh = 0x7fffffff;
        const DWORD flags = LOCKFILE_FAIL_IMMEDIATELY | (is_exclusive ? LOCKFILE_EXCLUSIVE_LOCK : 0);
        return LockFileEx(m_handle, flags, 0, 1, 0, &overlapped) != 0;
#else
        return ::flock(m_fd, (is_exclusive ? LOCK_EX : LOCK_SH) | LOCK_NB) == 0;
#endif
    }

#if defined(_WIN32)
    HANDLE m_handle{INVALID_HANDLE_VALUE};
#else
    int    m_fd{-1};
#endif
};

[[nodiscard]] auto make_result(const Recording_status status, std::string message) -> Recording_result
{
    return Recording_result{.recording_status = status, .message = std::move(message)};
}

// Whether the two versions of the header are the ones of this program; the refusals name both values
[[nodiscard]] auto find_version_refusal(const Json& json) -> std::optional<Recording_result>
{
    Json_reader format_reader{json};
    const int   format = format_reader.get_integer("format");
    if (!format_reader.is_ok()) {
        return make_result(Recording_status::bad_header, "The first line has no file format version");
    }
    if (format != recording_format_version) {
        return make_result(
            Recording_status::format_version,
            fmt::format("The recording has file format version {}, this program reads version {}", format, recording_format_version)
        );
    }
    Json_reader rules_reader{json};
    const int   rules = rules_reader.get_integer("rules_version");
    if (!rules_reader.is_ok()) {
        return make_result(Recording_status::bad_header, "The first line has no version of the rules");
    }
    if (rules != rules_version) {
        return make_result(
            Recording_status::rules_version,
            fmt::format("The recording has version {} of the rules, this program version {}", rules, rules_version)
        );
    }
    return std::nullopt;
}

// Finds the definitions of one header after the other. The files of a directory mostly have the same ones, which are read once.
class Definition_finder
{
public:
    explicit Definition_finder(const std::shared_ptr<const Tiles>& program_tiles)
        : m_program_tiles{program_tiles}
        , m_program_hash {get_definition_hash(*program_tiles)}
    {
    }

    // The result has the tiles or the refusal
    [[nodiscard]] auto find(const Json& header) -> Recording_result
    {
        Json_reader    reader{header};
        const uint64_t hash = reader.get_u64("definition_hash");
        if (!reader.is_ok()) {
            return make_result(Recording_status::bad_header, "The first line has no hash of the definitions");
        }
        std::vector<Definition_text> texts = read_definition_texts(reader, "definitions");
        if (!reader.is_ok()) {
            return make_result(Recording_status::bad_header, "The first line has no list of the texts of the definitions");
        }
        if (texts.empty()) {
            return (hash == m_program_hash) ? Recording_result{.tiles = m_program_tiles} : make_result(
                Recording_status::definitions,
                fmt::format("The recording has no unit and terrain definitions but only their hash {:016x}, and this program has {:016x}", hash, m_program_hash)
            );
        }
        if (!m_tiles || (texts != m_texts)) {
            std::string                  error;
            std::shared_ptr<const Tiles> tiles = make_tiles(texts, error);
            if (!tiles) {
                return make_result(Recording_status::definitions, fmt::format("The unit and terrain definitions of the recording cannot be used: {}", error));
            }
            m_tiles = std::move(tiles);
            m_texts = std::move(texts);
            m_hash  = get_definition_hash(*m_tiles);
        }
        if (hash != m_hash) {
            return make_result(
                Recording_status::definitions,
                fmt::format("The recording says that it has the unit and terrain definitions {:016x}, and those in it are {:016x}", hash, m_hash)
            );
        }
        return Recording_result{.tiles = m_tiles};
    }

private:
    std::shared_ptr<const Tiles> m_program_tiles;
    uint64_t                     m_program_hash{0};
    std::vector<Definition_text> m_texts; // of the last file that had usable ones
    std::shared_ptr<const Tiles> m_tiles;
    uint64_t                     m_hash{0};
};

// Players and start time of a header, which both the whole reader and the list need
[[nodiscard]] auto read_players(const Json& json, std::vector<Recorded_player>& out_players) -> bool
{
    Json_reader reader{json};
    const Json& array = reader.get_array("players");
    if (!reader.is_ok() || array.empty() || (array.size() > static_cast<std::size_t>(max_player_count))) {
        return false;
    }
    for (const Json& value : array) {
        Json_reader player_reader{value};
        Recorded_player player{
            .name = player_reader.get_string("name"),
            .kind = static_cast<Seat_kind>(player_reader.get_integer("kind", 0, static_cast<int>(Seat_kind::bot)))
        };
        if (player_reader.has("style")) {
            player.style = player_reader.get_style("style");
        }
        if (player_reader.has("style_display")) {
            player.style_display = player_reader.get_style_display("style_display");
        }
        if (!player_reader.is_ok() || !is_valid_player_name(player.name)) {
            return false;
        }
        out_players.push_back(std::move(player));
    }
    return true;
}

[[nodiscard]] auto c_str(const Win_reason reason) -> const char*
{
    return (reason == Win_reason::turn_limit) ? "turn_limit" : (reason == Win_reason::last_player) ? "last_player" : "none";
}

// Of the line of the end; files of older programs have none
[[nodiscard]] auto read_win_reason(Json_reader& reader) -> Win_reason
{
    if (!reader.has("reason")) {
        return Win_reason::none;
    }
    const std::string text = reader.get_string("reason");
    for (const Win_reason reason : {Win_reason::last_player, Win_reason::turn_limit}) {
        if (text == c_str(reason)) {
            return reason;
        }
    }
    reader.fail();
    return Win_reason::none;
}

// Files of older programs do not tell it. Their host has a seat when a human is the first player, as far as the file shows.
[[nodiscard]] auto read_host_role(const Json& json, Recording_header& header) -> bool
{
    Json_reader reader{json};
    header.host_role = reader.has("host_role")                            ? reader.get_host_role("host_role")
                     : (header.players.front().kind == Seat_kind::human) ? Host_role::player
                                                                          : Host_role::observer;
    return reader.is_ok();
}

[[nodiscard]] auto read_started(const Json& json, std::int64_t& out_started) -> bool
{
    Json_reader reader{json};
    if (!reader.has("started")) {
        return false;
    }
    out_started = reader.to_integer(json.at("started"), 0, max_started);
    return reader.is_ok();
}

[[nodiscard]] auto read_parameters_object(const Json& json, Game_parameters& out_parameters) -> bool
{
    Json_reader parent{json};
    if (!parent.has("parameters")) {
        return false;
    }
    Json_reader reader{json.at("parameters")};
    out_parameters.seed                  = reader.get_u64("seed");
    out_parameters.coastal_city_count    = reader.get_integer("coastal_city_count");
    out_parameters.land_city_count       = reader.get_integer("land_city_count");
    out_parameters.minimum_city_distance = reader.get_integer("minimum_city_distance");
    out_parameters.starting_city_count   = reader.get_integer("starting_city_count");
    out_parameters.protection_turn_count = reader.get_integer("protection_turn_count");
    out_parameters.starting_technology   = reader.get_integer("starting_technology");
    out_parameters.technology_factor     = reader.get_integer("technology_factor");
    out_parameters.production_factor     = reader.get_integer("production_factor");
    out_parameters.max_turn_count        = reader.get_integer("max_turn_count");
    out_parameters.enemy_health          = static_cast<Enemy_health>(reader.get_integer("enemy_health", 0, 1));
    // A recording of a game from before this parameter does not have it
    out_parameters.start_production      = reader.has("start_production") ? static_cast<Start_production>(reader.get_integer("start_production", 0, 1)) : Start_production::none;
    return reader.is_ok() && are_in_range(get_public_parameters(out_parameters));
}

[[nodiscard]] auto read_map_object(const Json& json, Map& out_map) -> bool
{
    Json_reader parent{json};
    if (!parent.has("map")) {
        return false;
    }
    Json_reader reader{json.at("map")};
    const int   width  = reader.get_integer("width",  1, Map::max_tile_count);
    const int   height = reader.get_integer("height", 1, Map::max_tile_count);
    const Json& tiles  = reader.get_array("tiles");
    if (!reader.is_ok() || ((static_cast<std::int64_t>(width) * height) > Map::max_tile_count) || (tiles.size() != (static_cast<std::size_t>(width) * static_cast<std::size_t>(height)))) {
        return false;
    }
    out_map.reset(width, height);
    std::size_t index = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const terrain_tile_t tile = static_cast<terrain_tile_t>(reader.to_integer(tiles[index++], 0, std::numeric_limits<terrain_tile_t>::max()));
            out_map.set_terrain_tile(Tile_coordinate{static_cast<coordinate_t>(x), static_cast<coordinate_t>(y)}, tile);
        }
    }
    return reader.is_ok();
}

[[nodiscard]] auto read_game_event(Json_reader& reader) -> Game_event
{
    Game_event event;
    event.type           = static_cast<Event_type >(reader.get_integer("type",  0, event_type_count - 1));
    event.cause          = static_cast<Event_cause>(reader.get_integer("cause", 0, event_cause_count - 1));
    event.player         = reader.get_integer("player",       no_player, max_player_count - 1);
    event.other_player   = reader.get_integer("other_player", no_player, max_player_count - 1);
    event.unit           = reader.get_u32("unit");
    event.unit_type      = reader.get_integer("unit_type", 0, max_parameter);
    event.location       = reader.get_coordinate("location");
    event.other_location = reader.get_coordinate("other_location");
    event.amount         = reader.get_integer("amount");
    event.seen_by        = reader.get_u32("seen_by"); // all bits for an event that has no place
    if (reader.has("other_seen_by")) {
        event.other_seen_by = reader.get_u32("other_seen_by");
    }
    read_battle(reader, event.participants, event.strikes);
    return event;
}

[[nodiscard]] auto event_to_json(const Game_event& event) -> Json
{
    Json json{
        {"type",           static_cast<unsigned int>(event.type)},
        {"cause",          static_cast<unsigned int>(event.cause)},
        {"player",         event.player},
        {"other_player",   event.other_player},
        {"unit",           event.unit},
        {"unit_type",      event.unit_type},
        {"location",       to_json(event.location)},
        {"other_location", to_json(event.other_location)},
        {"amount",         event.amount},
        {"seen_by",        event.seen_by}
    };
    if (event.other_seen_by != 0u) {
        json["other_seen_by"] = event.other_seen_by;
    }
    add_battle(json, event.participants, event.strikes);
    return json;
}

[[nodiscard]] auto to_line(const Json& json) -> std::string
{
    std::string line = json.dump(-1, ' ', false, Json::error_handler_t::replace);
    line += '\n';
    return line;
}

[[nodiscard]] auto are_names_ok(const Game_command& command) -> bool
{
    if (const Capture_command* const capture = std::get_if<Capture_command>(&command)) {
        return is_valid_city_name(capture->name);
    }
    if (const Rename_city_command* const rename = std::get_if<Rename_city_command>(&command)) {
        return is_valid_city_name(rename->name);
    }
    return true;
}

// Reads the lines after the first one; keeps what the lines say that the file as a whole must satisfy
class Line_reader
{
public:
    Line_reader(const std::shared_ptr<const Tiles>& program_tiles, Recording_result& result)
        : m_program_tiles{program_tiles}
        , m_result       {result}
    {
    }

    [[nodiscard]] auto read_header(const std::string_view line) -> bool
    {
        const Json json = parse(line);
        if (!json.is_object()) {
            m_result = make_result(Recording_status::bad_header, "The first line is not a JSON object");
            return false;
        }
        {
            Json_reader type_reader{json};
            if (type_reader.get_string("type") != "header") {
                m_result = make_result(Recording_status::bad_header, "The first line is not the header");
                return false;
            }
        }
        const std::optional<Recording_result> refusal = find_version_refusal(json);
        if (refusal.has_value()) {
            m_result = refusal.value();
            return false;
        }
        const Recording_result definitions = Definition_finder{m_program_tiles}.find(json);
        if (definitions.recording_status != Recording_status::ok) {
            m_result = definitions;
            return false;
        }
        Recording_header header;
        const bool       is_ok =
            read_players(json, header.players) &&
            read_host_role(json, header) &&
            read_parameters_object(json, header.parameters) &&
            read_map_object(json, header.map) &&
            read_started(json, m_started);
        if (!is_ok) {
            m_result = make_result(Recording_status::bad_header, "The first line has a player, a parameter or a map that no game has");
            return false;
        }
        header.definition_hash = get_definition_hash(*definitions.tiles);
        header.rules_version   = rules_version;
        m_result.tiles         = definitions.tiles;
        m_result.recording     = std::make_shared<Game_recording>();
        m_result.recording->header = std::move(header);
        return true;
    }

    // Empty when it fits
    [[nodiscard]] auto read_line(const std::string_view line) -> std::optional<std::string>
    {
        Game_recording& recording = *m_result.recording;
        const Json      json      = parse(line);
        if (!json.is_object()) {
            return "it is not a JSON object";
        }
        Json_reader       reader{json};
        const std::string type = reader.get_string("type");
        if (!reader.is_ok()) {
            return "it has no type";
        }
        const int player_count = static_cast<int>(recording.header.players.size());
        if (type == "command") {
            if (m_is_finished) {
                return "a command after the end of the game";
            }
            if (recording.commands.size() >= max_recording_command_count) {
                return "the recording has too many commands";
            }
            Recorded_command command;
            command.player = reader.get_integer("player", 0, player_count - 1);
            command.issuer = static_cast<Command_issuer>(reader.get_integer("issuer", 0, static_cast<int>(Command_issuer::host)));
            if (!reader.has("command") || !reader.has("events")) {
                return "it has no command or no events";
            }
            Json_reader command_reader{json.at("command")};
            command.command = read_command(command_reader);
            if (!command_reader.is_ok() || !are_names_ok(command.command)) {
                return "it has a command that no player can give";
            }
            const Json& events = reader.get_array("events");
            if (events.size() > max_recording_event_count) {
                return "it has too many events";
            }
            for (const Json& event_json : events) {
                Json_reader event_reader{event_json};
                command.events.push_back(read_game_event(event_reader));
                if (!event_reader.is_ok()) {
                    return "it has an event that no game can cause";
                }
            }
            if (reader.has("state_hash")) {
                command.state_hash = reader.get_u64("state_hash");
            }
            if (!reader.is_ok()) {
                return "a field is missing or has the wrong type or range";
            }
            recording.commands.push_back(std::move(command));
            return std::nullopt;
        }
        if (type == "note") {
            Recorded_note note;
            note.player   = reader.get_integer("player", 0, player_count - 1);
            note.position = reader.get_u64("position");
            note.text     = reader.get_string("text");
            if (!reader.is_ok() || !is_valid_note(note.text)) {
                return "it is no valid note";
            }
            if (note.position != recording.commands.size()) {
                return "its position is not the number of commands before it";
            }
            if (recording.notes.size() >= static_cast<std::size_t>(max_note_count) * static_cast<std::size_t>(max_player_count)) {
                return "the recording has too many notes";
            }
            recording.notes.push_back(std::move(note));
            return std::nullopt;
        }
        if (type == "message") {
            Recorded_message message;
            message.player   = reader.get_integer("player",   0,         player_count - 1);
            message.receiver = reader.get_integer("receiver", no_player, player_count - 1);
            message.position = reader.get_u64("position");
            message.text     = reader.get_string("text");
            if (!reader.is_ok() || !is_valid_player_message(message.text) || (message.receiver == message.player)) {
                return "it is no valid message";
            }
            if (message.position != recording.commands.size()) {
                return "its position is not the number of commands before it";
            }
            if (recording.messages.size() >= static_cast<std::size_t>(max_game_message_count) * static_cast<std::size_t>(max_player_count)) {
                return "the recording has too many messages";
            }
            recording.messages.push_back(std::move(message));
            return std::nullopt;
        }
        if (type == "turn_end") {
            return check_turn_end(json, recording);
        }
        if (type == "end") {
            if (m_is_finished) {
                return "a second end of the game";
            }
            static_cast<void>(reader.get_integer("winner", no_player, player_count - 1));
            const std::uint64_t count = reader.get_u64("commands");
            static_cast<void>(reader.get_integer("turn", 0, highest_turn));
            static_cast<void>(read_win_reason(reader));
            if (!reader.is_ok() || (count != recording.commands.size())) {
                return "it is no valid end of the game";
            }
            m_is_finished = true;
            return std::nullopt;
        }
        return "it has an unknown type";
    }

    [[nodiscard]] auto is_finished() const -> bool { return m_is_finished; }

private:
    [[nodiscard]] auto check_turn_end(const Json& json, const Game_recording& recording) -> std::optional<std::string>
    {
        Json_reader reader{json};
        const std::uint64_t position = reader.get_u64("position");
        static_cast<void>(reader.get_integer("turn", 0, highest_turn));
        static_cast<void>(reader.get_u64("hash"));
        const Json& players = reader.get_array("players");
        if (!reader.is_ok() || (position != recording.commands.size()) || (players.size() > static_cast<std::size_t>(max_player_count))) {
            return "it is no valid end of a turn";
        }
        for (const Json& player_json : players) {
            Json_reader player_reader{player_json};
            static_cast<void>(player_reader.get_integer("cities", 0, max_parameter * 1000));
            const Json& units = player_reader.get_groups("units", 2);
            for (const Json& value : units) {
                static_cast<void>(player_reader.to_integer(value, 0, max_parameter * 1000));
            }
            if (!player_reader.is_ok()) {
                return "it is no valid end of a turn";
            }
        }
        return std::nullopt;
    }

    const std::shared_ptr<const Tiles>& m_program_tiles;
    Recording_result&                   m_result;
    bool              m_is_finished{false};
    std::int64_t      m_started{0};
};

// Reads the first line of an open file, to the limit of a header
[[nodiscard]] auto read_first_line(Native_file& file, std::string& out_line, std::size_t& out_line_end) -> Recording_status
{
    out_line.clear();
    std::string chunk(read_chunk_size, '\0');
    for (;;) {
        std::size_t count = 0;
        if (!file.read(chunk.data(), chunk.size(), count)) {
            return Recording_status::cannot_open;
        }
        const std::size_t line_feed = std::string_view{chunk.data(), count}.find('\n');
        if (line_feed != std::string_view::npos) {
            out_line.append(chunk.data(), line_feed);
            out_line_end = out_line.size() + 1;
            return (out_line.size() > max_recording_header_size) ? Recording_status::line_too_long : Recording_status::ok;
        }
        out_line.append(chunk.data(), count);
        if (out_line.size() > max_recording_header_size) {
            return Recording_status::line_too_long;
        }
        if (count < chunk.size()) {
            return Recording_status::empty; // no line feed: the first line is cut
        }
    }
}

enum class Tail_content : unsigned int {
    texts_only = 0, // notes and messages, or no whole line: the end of the game can be before them
    other
};

// Takes the winner and the turn from the last lines of a file, which are complete
[[nodiscard]] auto read_last_lines(std::string_view lines, Recording_summary& summary) -> Tail_content
{
    Tail_content content = Tail_content::texts_only;
    while (!lines.empty()) {
        lines.remove_suffix(1);
        const std::size_t previous = lines.rfind('\n');
        const std::string_view line = (previous == std::string_view::npos) ? lines : lines.substr(previous + 1);
        lines = (previous == std::string_view::npos) ? std::string_view{} : lines.substr(0, previous + 1);
        const Json        line_json = parse(line);
        Json_reader       reader{line_json};
        const std::string type = reader.get_string("type");
        if (reader.is_ok() && ((type == "note") || (type == "message"))) {
            continue;
        }
        content = Tail_content::other;
        if (!reader.is_ok()) {
            continue;
        }
        if (type == "end") {
            Json_reader end_reader{line_json};
            summary.winner      = end_reader.get_integer("winner", no_player, static_cast<int>(summary.players.size()) - 1);
            summary.turn        = end_reader.get_integer("turn", 0, highest_turn);
            summary.win_reason  = read_win_reason(end_reader);
            summary.is_finished = end_reader.is_ok();
            if (!summary.is_finished) {
                summary.winner = no_player; // an end line that no game of these players writes
            }
            break;
        }
        if (type == "turn_end") {
            Json_reader turn_reader{line_json};
            summary.turn = turn_reader.get_integer("turn", 0, highest_turn);
            break;
        }
    }
    return content;
}

[[nodiscard]] auto make_file_text(const std::int64_t started) -> std::string
{
    const std::time_t time = static_cast<std::time_t>(started);
    std::tm           local{};
#if defined(_WIN32)
    localtime_s(&local, &time);
#else
    localtime_r(&time, &local);
#endif
    return fmt::format(
        "{:04}-{:02}-{:02}_{:02}-{:02}-{:02}",
        local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, local.tm_hour, local.tm_min, local.tm_sec
    );
}

[[nodiscard]] auto make_name_part(const std::string& name) -> std::string
{
    constexpr std::size_t max_length = 12;
    std::string           part;
    for (const char c : name) {
        const bool is_plain = ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')) || (c == '-');
        const char out      = is_plain ? c : '_';
        if ((out == '_') && (part.empty() || (part.back() == '_'))) {
            continue; // no run of them, none at the start
        }
        part += out;
        if (part.size() >= max_length) {
            break;
        }
    }
    while (!part.empty() && (part.back() == '_')) {
        part.pop_back();
    }
    return part.empty() ? std::string{"player"} : part;
}

} // namespace

auto c_str(const Recording_status status) -> const char*
{
    switch (status) {
        case Recording_status::ok:             return "ok";
        case Recording_status::cannot_open:    return "cannot_open";
        case Recording_status::locked:         return "locked";
        case Recording_status::empty:          return "empty";
        case Recording_status::too_large:      return "too_large";
        case Recording_status::line_too_long:  return "line_too_long";
        case Recording_status::bad_line:       return "bad_line";
        case Recording_status::bad_header:     return "bad_header";
        case Recording_status::format_version: return "format_version";
        case Recording_status::rules_version:  return "rules_version";
        case Recording_status::definitions:    return "definitions";
        default:                               return "?";
    }
}

auto read_recording_text(const std::shared_ptr<const Tiles>& tiles, const std::string_view text) -> Recording_result
{
    if (text.size() > max_recording_file_size) {
        return make_result(Recording_status::too_large, fmt::format("The file has {} bytes, the limit is {}", text.size(), max_recording_file_size));
    }
    Recording_result result;
    Line_reader      reader{tiles, result};
    std::size_t      position    = 0;
    std::size_t      line_number = 0;
    while (position < text.size()) {
        const std::size_t line_feed = text.find('\n', position);
        if (line_feed == std::string_view::npos) {
            result.dropped_last_line = true; // cut: a complete line has its line feed
            break;
        }
        ++line_number;
        const std::string_view line  = text.substr(position, line_feed - position);
        const std::size_t      limit = (line_number == 1) ? max_recording_header_size : max_recording_line_size;
        if (line.size() > limit) {
            return make_result(Recording_status::line_too_long, fmt::format("Line {} has {} bytes, the limit is {}", line_number, line.size(), limit));
        }
        if (!is_utf8(line)) {
            return make_result((line_number == 1) ? Recording_status::bad_header : Recording_status::bad_line, fmt::format("Line {} is not UTF-8 text", line_number));
        }
        if (line_number == 1) {
            if (!reader.read_header(line)) {
                return result;
            }
        } else {
            const std::optional<std::string> error = reader.read_line(line);
            if (error.has_value()) {
                return make_result(Recording_status::bad_line, fmt::format("Line {} is not part of a recording: {}", line_number, error.value()));
            }
        }
        position = line_feed + 1;
    }
    if (line_number == 0) {
        return make_result(Recording_status::empty, "The file has no complete first line");
    }
    result.is_finished = reader.is_finished();
    return result;
}

auto read_recording_bytes(const std::filesystem::path& path, std::string& out_text) -> Recording_result
{
    Native_file file;
    std::string error;
    const Open_result opened = file.open_shared(path, error);
    if (opened == Open_result::locked) {
        return make_result(Recording_status::locked, "The game is still being played");
    }
    if (opened != Open_result::ok) {
        return make_result(Recording_status::cannot_open, fmt::format("The file cannot be opened: {}", error));
    }
    const std::uint64_t size = file.get_size();
    if (size > max_recording_file_size) {
        return make_result(Recording_status::too_large, fmt::format("The file has {} bytes, the limit is {}", size, max_recording_file_size));
    }
    out_text.assign(static_cast<std::size_t>(size), '\0');
    std::size_t count = 0;
    if (!file.read(out_text.data(), out_text.size(), count)) {
        return make_result(Recording_status::cannot_open, "The file cannot be read");
    }
    out_text.resize(count);
    return {};
}

auto read_recording_file(const std::shared_ptr<const Tiles>& tiles, const std::filesystem::path& path) -> Recording_result
{
    std::string            text;
    const Recording_result result = read_recording_bytes(path, text);
    return (result.recording_status == Recording_status::ok) ? read_recording_text(tiles, text) : result;
}

namespace {

[[nodiscard]] auto read_summary(Definition_finder& definition_finder, const std::filesystem::path& path) -> Recording_summary
{
    Recording_summary summary;
    summary.path = path;
    const auto fail = [&summary](const Recording_status status, std::string message) -> Recording_summary {
        summary.recording_status = status;
        summary.message          = std::move(message);
        return summary;
    };
    Native_file file;
    std::string error;
    const Open_result opened = file.open_shared(path, error);
    if (opened == Open_result::locked) {
        return fail(Recording_status::locked, "The game is still being played");
    }
    if (opened != Open_result::ok) {
        return fail(Recording_status::cannot_open, fmt::format("The file cannot be opened: {}", error));
    }
    summary.file_size = file.get_size();
    std::string first_line;
    std::size_t header_size = 0;
    const Recording_status first = read_first_line(file, first_line, header_size);
    if (first == Recording_status::empty) {
        return fail(first, "The file has no complete first line");
    }
    if (first == Recording_status::line_too_long) {
        return fail(first, fmt::format("The first line has more than {} bytes", max_recording_header_size));
    }
    if (first != Recording_status::ok) {
        return fail(first, "The file cannot be read");
    }
    const Json json = parse(first_line);
    if (!json.is_object()) {
        return fail(Recording_status::bad_header, "The first line is not a JSON object");
    }
    const std::optional<Recording_result> version_refusal = find_version_refusal(json);
    const Recording_result                refusal         = version_refusal.has_value() ? version_refusal.value() : definition_finder.find(json);
    if (refusal.recording_status != Recording_status::ok) {
        const Recording_status status = refusal.recording_status;
        if ((status == Recording_status::rules_version) || (status == Recording_status::definitions)) {
            // The format is right, so the list can still say who played and when
            if (!read_players(json, summary.players) || !read_started(json, summary.started)) {
                summary.players.clear();
                summary.started = 0;
            }
        }
        return fail(status, refusal.message);
    }
    if (!read_players(json, summary.players) || !read_started(json, summary.started)) {
        return fail(Recording_status::bad_header, "The first line has no players or no start time");
    }
    if (summary.file_size <= header_size) {
        return summary;
    }

    // The last lines tell how far the game went. Only notes and messages follow the end of a game, so a tail of them is
    // read again longer; also one that is all inside of one line.
    std::string tail;
    for (std::uint64_t tail_size = summary_tail_size;; tail_size *= 4) {
        const std::uint64_t tail_start = std::max<std::uint64_t>(header_size, (summary.file_size > tail_size) ? (summary.file_size - tail_size) : 0u);
        std::size_t         count      = 0;
        tail.resize(static_cast<std::size_t>(summary.file_size - tail_start));
        if (!file.seek(tail_start) || !file.read(tail.data(), tail.size(), count)) {
            return fail(Recording_status::cannot_open, "The file cannot be read");
        }
        tail.resize(count);
        std::size_t begin = 0;
        if (tail_start > header_size) {
            const std::size_t first_line_feed = tail.find('\n');
            begin = (first_line_feed == std::string::npos) ? tail.size() : (first_line_feed + 1); // the first line is cut
        }
        std::size_t end = tail.rfind('\n');
        end = (end == std::string::npos) ? begin : (end + 1); // the last line is cut when it has no line feed
        const std::string_view lines       = std::string_view{tail}.substr(begin, end - begin);
        const bool             is_at_limit = (tail_start == header_size) || (tail_size >= max_notes_size);
        if ((read_last_lines(lines, summary) == Tail_content::other) || is_at_limit) {
            break;
        }
    }
    return summary;
}

}

auto read_recording_summary(const std::shared_ptr<const Tiles>& tiles, const std::filesystem::path& path) -> Recording_summary
{
    Definition_finder definition_finder{tiles};
    return read_summary(definition_finder, path);
}

auto list_recordings(const std::shared_ptr<const Tiles>& tiles, const std::filesystem::path& directory) -> std::vector<Recording_summary>
{
    std::vector<std::filesystem::path> paths;
    std::error_code                    error;
    for (std::filesystem::directory_iterator i{directory, error}; !error && (i != std::filesystem::directory_iterator{}); i.increment(error)) {
        std::error_code status_error;
        if (i->is_regular_file(status_error) && (i->path().extension() == c_recording_extension)) {
            paths.push_back(i->path());
        }
    }
    // The names begin with the date, so this is newest first
    std::sort(paths.begin(), paths.end(), [](const std::filesystem::path& lhs, const std::filesystem::path& rhs) -> bool { return lhs.filename() > rhs.filename(); });
    std::vector<Recording_summary> summaries;
    summaries.reserve(paths.size());
    Definition_finder definition_finder{tiles};
    for (const std::filesystem::path& path : paths) {
        summaries.push_back(read_summary(definition_finder, path));
    }
    return summaries;
}

namespace {

[[nodiscard]] auto move_recording(const std::filesystem::path& path, const std::filesystem::path& directory) -> bool
{
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    const std::filesystem::path target = directory / path.filename();
    if (error || std::filesystem::exists(target, error) || error) {
        return false;
    }
    std::filesystem::rename(path, target, error);
    return !error;
}

}

auto archive_recording(const std::filesystem::path& path) -> bool
{
    return move_recording(path, path.parent_path() / c_archive_directory);
}

auto restore_recording(const std::filesystem::path& path) -> bool
{
    const std::filesystem::path directory = path.parent_path();
    return (directory.filename() == c_archive_directory) && move_recording(path, directory.parent_path());
}

auto delete_recording(const std::filesystem::path& path) -> bool
{
    std::error_code error;
    return std::filesystem::remove(path, error) && !error;
}

auto make_recording_file_name(const std::int64_t started, const std::span<const Recorded_player> players) -> std::string
{
    std::string name = make_file_text(started);
    for (const Recorded_player& player : players) {
        name += '_';
        name += make_name_part(player.name);
    }
    return name;
}

class Recording_writer::File : public Native_file
{
};

Recording_writer::Recording_writer() = default;

Recording_writer::~Recording_writer() noexcept = default;

auto Recording_writer::open(
    const std::filesystem::path&           directory,
    const Recording_header&                header,
    const std::span<const Definition_text> definitions,
    const std::int64_t                     started
) -> bool
{
    std::error_code directory_error;
    std::filesystem::create_directories(directory, directory_error);
    if (directory_error) {
        m_error = fmt::format("The directory {} cannot be made: {}", erhe::file::to_string(directory), directory_error.message());
        return false;
    }
    const std::string stem = make_recording_file_name(started, header.players);
    m_file = std::make_unique<File>();
    bool is_created = false;
    for (int attempt = 0; (attempt < 1000) && !is_created; ++attempt) {
        const std::string file_name = (attempt == 0) ? (stem + c_recording_extension) : fmt::format("{}_{}{}", stem, attempt + 1, c_recording_extension);
        m_path = directory / file_name;
        std::string      error;
        const Open_result result = m_file->create_locked(m_path, error);
        if (result == Open_result::exists) {
            continue; // a recording is never overwritten
        }
        if (result != Open_result::ok) {
            m_error = fmt::format("The file {} cannot be made: {}", erhe::file::to_string(m_path), error);
            return false;
        }
        is_created = true;
    }
    if (!is_created) {
        m_error = fmt::format("No new file name was free for {}", stem);
        return false;
    }

    Json players = Json::array();
    for (const Recorded_player& player : header.players) {
        Json& json = players.emplace_back(Json{{"name", player.name}, {"kind", static_cast<unsigned int>(player.kind)}});
        if (!player.style.empty()) {
            json["style"]         = player.style;
            json["style_display"] = static_cast<unsigned int>(player.style_display);
        }
    }
    Json tiles = Json::array();
    header.map.for_each_tile(
        [&header, &tiles](const Tile_coordinate position) -> void { tiles.push_back(header.map.get_terrain_tile(position)); }
    );
    const Game_parameters& parameters = header.parameters;
    const Json line{
        {"type",            "header"},
        {"format",          recording_format_version},
        {"rules_version",   header.rules_version},
        {"definition_hash", header.definition_hash},
        {"started",         started},
        {"players",         players},
        {"host_role",       static_cast<unsigned int>(header.host_role)},
        {"parameters", Json{
            {"seed",                  parameters.seed},
            {"coastal_city_count",    parameters.coastal_city_count},
            {"land_city_count",       parameters.land_city_count},
            {"minimum_city_distance", parameters.minimum_city_distance},
            {"starting_city_count",   parameters.starting_city_count},
            {"protection_turn_count", parameters.protection_turn_count},
            {"starting_technology",   parameters.starting_technology},
            {"technology_factor",     parameters.technology_factor},
            {"production_factor",     parameters.production_factor},
            {"max_turn_count",        parameters.max_turn_count},
            {"enemy_health",          static_cast<unsigned int>(parameters.enemy_health)},
            {"start_production",      static_cast<unsigned int>(parameters.start_production)}
        }},
        {"map", Json{{"width", header.map.width()}, {"height", header.map.height()}, {"tiles", tiles}}},
        {"definitions",     to_json(definitions)}
    };
    write_line(to_line(line), max_recording_header_size);
    return !has_failed();
}

void Recording_writer::write_lines(const std::string_view lines)
{
    write_bytes(lines);
}

void Recording_writer::write_line(const std::string& line, const std::size_t limit)
{
    if (m_error.empty() && (line.size() > limit)) {
        m_error = fmt::format("A line of {} bytes is longer than the {} that a recording takes", line.size(), limit);
    }
    write_bytes(line);
}

void Recording_writer::write_bytes(const std::string_view bytes)
{
    if (!m_error.empty() || !m_file) {
        return;
    }
    if ((m_size + bytes.size()) > max_recording_file_size) {
        m_error = fmt::format("The file {} is full: a recording has at most {} bytes. It ends here and can be opened", erhe::file::to_string(m_path), max_recording_file_size);
        return;
    }
    std::string error;
    if (!m_file->write_all(bytes, error)) {
        m_error = fmt::format("The file {} cannot be written: {}", erhe::file::to_string(m_path), error);
        return;
    }
    m_size += bytes.size();
}

void Recording_writer::write_command(const Tiles& tiles, const Game_state& state, const std::size_t command_count, const Recorded_command& command)
{
    if (m_error.empty() && ((command_count > max_recording_command_count) || (command.events.size() > max_recording_event_count))) {
        m_error = fmt::format(
            "Command {} with {} events is more than a recording takes: {} commands with {} events each",
            command_count, command.events.size(), max_recording_command_count, max_recording_event_count
        );
        return;
    }
    Json events = Json::array();
    for (const Game_event& event : command.events) {
        events.push_back(event_to_json(event));
    }
    Json line{
        {"type",    "command"},
        {"player",  command.player},
        {"issuer",  static_cast<unsigned int>(command.issuer)},
        {"command", to_json(command.command)},
        {"events",  events}
    };
    if (command.state_hash.has_value()) {
        line["state_hash"] = command.state_hash.value();
    }
    write_line(to_line(line), max_recording_line_size);
    if (command.state_hash.has_value()) {
        Json players = Json::array();
        for (int player = 0; player < static_cast<int>(state.players.size()); ++player) {
            int                      city_count = 0;
            std::vector<int>         counts(tiles.get_unit_type_count(), 0);
            for (const Unit& unit : state.units) {
                if (unit.player != player) {
                    continue;
                }
                if (is_city(tiles, unit)) {
                    ++city_count;
                } else {
                    ++counts[static_cast<std::size_t>(unit.type)];
                }
            }
            Json units = Json::array();
            for (std::size_t type = 0; type < counts.size(); ++type) {
                if (counts[type] > 0) {
                    units.push_back(type);
                    units.push_back(counts[type]);
                }
            }
            players.push_back(Json{{"cities", city_count}, {"units", units}});
        }
        write_line(
            to_line(Json{{"type", "turn_end"}, {"position", command_count}, {"turn", state.turn}, {"hash", command.state_hash.value()}, {"players", players}}),
            max_recording_line_size
        );
    }
    if (state.winner != no_player) {
        write_line(
            to_line(Json{{"type", "end"}, {"winner", state.winner}, {"reason", c_str(get_win_reason(state))}, {"turn", state.turn}, {"commands", command_count}}),
            max_recording_line_size
        );
    }
}

void Recording_writer::write_note(const Recorded_note& note)
{
    write_line(to_line(Json{{"type", "note"}, {"player", note.player}, {"position", note.position}, {"text", note.text}}), max_recording_line_size);
}

void Recording_writer::write_message(const Recorded_message& message)
{
    write_line(
        to_line(Json{{"type", "message"}, {"player", message.player}, {"receiver", message.receiver}, {"position", message.position}, {"text", message.text}}),
        max_recording_line_size
    );
}

auto Recording_writer::has_failed() const -> bool
{
    return !m_error.empty();
}

auto Recording_writer::get_error() const -> const std::string&
{
    return m_error;
}

auto Recording_writer::get_path() const -> const std::filesystem::path&
{
    return m_path;
}

} // namespace power_deluxe
