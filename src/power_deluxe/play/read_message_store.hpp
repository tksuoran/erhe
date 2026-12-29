#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace power_deluxe {

class Player_message;

// Finds the message again in the same game, also when that goes on from its recording and all have new tokens
[[nodiscard]] auto get_read_mark(std::span<const std::string> player_names, int player, const Player_message& message) -> uint64_t;

// Keeps the mark of the last message that this user has read, one for each of the newest games, after the program ends.
// It has no text of a message.
class Read_message_store
{
public:
    static constexpr std::size_t max_mark_count = 16;

    explicit Read_message_store(const std::filesystem::path& path);

    // Of one game; old_mark is the one before, or 0. Reads the file again first, since other programs write too.
    void replace(uint64_t old_mark, uint64_t mark);

    [[nodiscard]] auto has(uint64_t mark) const -> bool;

private:
    void load();

    std::filesystem::path m_path;
    std::vector<uint64_t> m_marks; // the newest last
};

} // namespace power_deluxe
