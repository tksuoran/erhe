#pragma once

#include "unit_orders.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace power_deluxe {

// The orders of one player in one game
class Saved_game_orders
{
public:
    uint64_t                 id     {0}; // of the game in this store; 0: not in it yet
    uint64_t                 players{0}; // hash of the names and of the own place
    int                      turn   {0};
    std::vector<Saved_order> orders;     // in the order of the unit ids

    auto operator==(const Saved_game_orders& other) const -> bool = default;
};

[[nodiscard]] auto get_players_hash(std::span<const std::string> player_names, int player) -> uint64_t;

// Keeps the orders of this user in the newest games after the program ends (doc/power_deluxe.md "Orders that are kept")
class Unit_order_store
{
public:
    static constexpr std::size_t max_game_count = 16;

    explicit Unit_order_store(const std::filesystem::path& path);

    void load(); // again, since other programs write too

    // In place of those with the same id. Without orders the game is removed. Returns the id, a new one for 0.
    auto save(const Saved_game_orders& game) -> uint64_t;

    // Of the same players: the game in which most orders fit the units of the state; nullptr when none does
    [[nodiscard]] auto find(uint64_t players, const Game_state& state, int player) const -> const Saved_game_orders*;

private:
    void write() const;

    std::filesystem::path          m_path;
    std::vector<Saved_game_orders> m_games; // the newest last
};

} // namespace power_deluxe
