#pragma once

#include "erhe_net/shared_key.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace power_deluxe {

// Who can join the game of a host
enum class Host_access : unsigned int {
    open = 0,     // who reaches the port; the connection is not encrypted
    by_invitation // who has the key of the lobby; the connection is encrypted
};

// Where the players of a host can be
enum class Host_reach : unsigned int {
    local_network = 0,
    opened_by_router, // power_deluxe asks the router for the port; only with Host_access::by_invitation, as the next one
    forwarded_by_hand // the host has set up the router and gives the public address
};

[[nodiscard]] auto get_required_access(Host_reach reach, Host_access access) -> Host_access; // the access, or the one that the reach needs

constexpr std::size_t max_invitation_length = 400; // bytes

// Where a game is and the key to it (doc/power_deluxe.md "Invitations"). Its text is as secret as the key: only for the
// clipboard and the fields of Join Game.
class Invitation
{
public:
    std::string           address; // a name, or an IPv4 or IPv6 address without brackets
    int                   port{0};
    erhe::net::Shared_key key;

    [[nodiscard]] auto operator==(const Invitation& other) const -> bool = default;
};

// Where players elsewhere find a host whose port is forwarded by hand
class Public_address
{
public:
    std::string        address; // a name or an IPv4 address
    std::optional<int> port;    // of the router, when it is another one than that of the lobby

    [[nodiscard]] auto operator==(const Public_address& other) const -> bool = default;
};

// "<address>" or "<address>:<port>", by the rules of an invitation, but without IPv6, which a lobby does not listen to
[[nodiscard]] auto parse_public_address(std::string_view text) -> std::optional<Public_address>;

// 26 digits and letters (Crockford base32: no I, L, O and U) in groups of 4
[[nodiscard]] auto make_key_text (const erhe::net::Shared_key& key) -> std::string;
[[nodiscard]] auto parse_key_text(std::string_view text) -> std::optional<erhe::net::Shared_key>; // also without groups and in lower case

// "power_deluxe <address>:<port> <key>"
[[nodiscard]] auto make_invitation_text(const Invitation& invitation) -> std::string;

// Takes any text; empty when it is no complete invitation
[[nodiscard]] auto parse_invitation(std::string_view text) -> std::optional<Invitation>;

// The same of a game that is open to all in the network: "power_deluxe <address>:<port>"
[[nodiscard]] auto make_open_invitation_text(const std::string& address, int port) -> std::string;
[[nodiscard]] auto parse_open_invitation    (std::string_view text) -> std::optional<Public_address>; // always with a port; "<address>:<port>" alone is enough

} // namespace power_deluxe
