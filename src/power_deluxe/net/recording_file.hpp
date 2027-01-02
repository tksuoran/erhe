#pragma once

// A recording on disk: JSON Lines, one line per command (doc/power_deluxe.md "Recording files")

#include "game_recording.hpp"
#include "game_state.hpp"
#include "tiles.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace power_deluxe {

constexpr int           recording_format_version = 2;
constexpr std::size_t   max_recording_header_size = 2 * 1024 * 1024; // bytes of the first line
constexpr std::size_t   max_recording_event_count = 4096;            // of one command
constexpr std::size_t   max_recorded_event_size   = 320;             // bytes, each number with the most digits, without a battle
constexpr std::size_t   max_recording_line_size   = (max_recording_event_count * max_recorded_event_size) + (64 * 1024); // bytes of every other line; the rest is for the command and its battle
constexpr std::uint64_t max_recording_file_size   = 128ull * 1024 * 1024;
constexpr std::size_t   max_recording_command_count = 2'000'000;
constexpr const char*   c_recording_extension     = ".jsonl";

enum class Recording_status : unsigned int {
    ok = 0,
    cannot_open,    // the message has the reason of the system
    locked,         // the game is still being played
    empty,          // no complete first line
    too_large,
    line_too_long,
    bad_line,       // a line that is no valid command, note or end; the message names it
    bad_header,
    format_version, // the messages of these two name both values
    rules_version,
    definitions     // no game can be played with them, or they are not those that the header tells
};

[[nodiscard]] auto c_str(Recording_status status) -> const char*;

class Recording_result
{
public:
    Recording_status                recording_status{Recording_status::ok};
    std::string                     message;               // empty when ok
    std::shared_ptr<Game_recording> recording;             // when ok
    std::shared_ptr<const Tiles>    tiles;                 // the same: the definitions that the game was played with
    bool                            dropped_last_line{false}; // a last line without its line feed
    bool                            is_finished{false};    // the file has the end of the game
};

// Of a whole file or of its text. The first line is the header, then commands, notes, ends of turns and the end of the game.
// A last line without a line feed was cut and is dropped; a bad line in the middle refuses the file.
// The definitions are those in the header; tiles, those of the program, are only for a file without any that tells the same hash.
[[nodiscard]] auto read_recording_text(const std::shared_ptr<const Tiles>& tiles, std::string_view text) -> Recording_result;
// The bytes of a file that no host writes, for read_recording_text(); ok or why it does not open
[[nodiscard]] auto read_recording_bytes(const std::filesystem::path& path, std::string& out_text) -> Recording_result;
[[nodiscard]] auto read_recording_file(const std::shared_ptr<const Tiles>& tiles, const std::filesystem::path& path) -> Recording_result;

// What the list of recordings shows of one file, found from its first line and its last lines only
class Recording_summary
{
public:
    std::filesystem::path        path;
    Recording_status             recording_status{Recording_status::ok};
    std::string                  message;       // why it does not open
    std::int64_t                 started{0};    // seconds since 1970
    std::vector<Recorded_player> players;
    bool                         is_finished{false};
    int                          winner{no_player};
    Win_reason                   win_reason{Win_reason::none}; // none in a file that does not tell
    int                          turn{0};       // at the end as far as the file goes; 0 when not known
    std::uint64_t                file_size{0};
};

[[nodiscard]] auto read_recording_summary(const std::shared_ptr<const Tiles>& tiles, const std::filesystem::path& path) -> Recording_summary;

// The files of the directory that end in .jsonl, newest first; empty when there is none
[[nodiscard]] auto list_recordings(const std::shared_ptr<const Tiles>& tiles, const std::filesystem::path& directory) -> std::vector<Recording_summary>;

// A game that is put away is in this directory inside the one of the recordings; list_recordings() of that one does not list it
constexpr const char* c_archive_directory = "archive";

// Each is false, and changes nothing, when the file can not be moved or removed or another one has its name there
[[nodiscard]] auto archive_recording(const std::filesystem::path& path) -> bool; // into c_archive_directory beside it
[[nodiscard]] auto restore_recording(const std::filesystem::path& path) -> bool; // out of c_archive_directory
[[nodiscard]] auto delete_recording (const std::filesystem::path& path) -> bool;

// <date>_<time>_<names>.jsonl; names are cut to what any file system takes
[[nodiscard]] auto make_recording_file_name(std::int64_t started, std::span<const Recorded_player> players) -> std::string;

// The lines of a file for the file of a game that goes on: those of the messages, which older files have, are left out
void copy_without_messages(std::string_view lines, std::string& out_lines);

// Writes a game to a new file as it is played, and holds the lock of the operating system that tells
// readers that the game is not over; the lock goes with the process, also when it is killed.
class Recording_writer
{
public:
    Recording_writer();
    ~Recording_writer() noexcept;
    Recording_writer(const Recording_writer&) = delete;
    auto operator=(const Recording_writer&) -> Recording_writer& = delete;

    // Creates a file that did not exist; false when it can not, and get_error() tells why
    [[nodiscard]] auto open(
        const std::filesystem::path&  directory,
        const Recording_header&       header,
        std::span<const Definition_text> definitions,
        std::int64_t                  started
    ) -> bool;

    // The command is the last one of the recording; the state is the one after it. Adds the end of the turn and the end of the game.
    void write_command(const Tiles& tiles, const Game_state& state, std::size_t command_count, const Recorded_command& command);
    void write_note   (const Recorded_note& note);
    void write_lines  (std::string_view lines); // of the file that this game goes on from, each with its line feed

    [[nodiscard]] auto has_failed() const -> bool;
    [[nodiscard]] auto get_error () const -> const std::string&; // of the first failure
    [[nodiscard]] auto get_path  () const -> const std::filesystem::path&;

private:
    class File;

    void write_line (const std::string& line, std::size_t limit);
    void write_bytes(std::string_view bytes); // unless the file would become larger than a reader takes

    std::unique_ptr<File> m_file;
    std::filesystem::path m_path;
    std::uint64_t         m_size{0};
    std::string           m_error;
};

} // namespace power_deluxe
