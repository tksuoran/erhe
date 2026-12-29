#pragma once

#include "erhe_net/shared_key.hpp"

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace power_deluxe {

// What a player needs to come back to a game; the token gives the place in it to anyone who has it, and the key the way into the game
class Rejoin_ticket
{
public:
    std::string address;
    int         port{0};
    std::string player_name;
    std::string token;
    std::optional<erhe::net::Shared_key> key; // of a game that requires an invitation
    std::string host_name; // to show it; empty when it is not known

    auto operator==(const Rejoin_ticket& other) const -> bool = default;
};

// Keeps the tickets of this user after the program ends, one file for each, so that several programs can share the
// directory. A ticket replaces an older one with the same address, port and name, and the oldest ones are removed.
class Rejoin_store
{
public:
    static constexpr std::size_t max_ticket_count = 4;

    explicit Rejoin_store(const std::filesystem::path& directory);

    void load  (); // again, since other programs write too
    void save  (const Rejoin_ticket& ticket);
    void remove(const Rejoin_ticket& ticket); // not when the file has a later token

    [[nodiscard]] auto get_tickets() const -> std::span<const Rejoin_ticket>; // newest first

private:
    [[nodiscard]] auto get_path(const Rejoin_ticket& ticket) const -> std::filesystem::path;

    std::filesystem::path      m_directory;
    std::vector<Rejoin_ticket> m_tickets;
};

} // namespace power_deluxe
