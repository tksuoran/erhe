#include "session_fixture.hpp"

#include "invitation.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace power_deluxe::test {

namespace {

using erhe::net::Shared_key;

[[nodiscard]] auto make_key(const uint8_t first_byte) -> Shared_key
{
    std::array<uint8_t, Shared_key::byte_count> bytes{};
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        bytes[i] = static_cast<uint8_t>(first_byte + (i * 37));
    }
    return Shared_key{bytes};
}

}

TEST(Invitation, a_key_is_read_back_from_its_text)
{
    for (int i = 0; i < 256; ++i) {
        const Shared_key  key  = make_key(static_cast<uint8_t>(i));
        const std::string text = make_key_text(key);
        ASSERT_EQ(text.size(), 32u) << text; // 26 digits and 6 hyphens
        ASSERT_EQ(text.find_first_not_of("0123456789ABCDEFGHJKMNPQRSTVWXYZ-"), std::string::npos) << text;
        const std::optional<Shared_key> parsed = parse_key_text(text);
        ASSERT_TRUE(parsed.has_value()) << text;
        EXPECT_TRUE(parsed.value() == key) << text;
    }
    const std::array<uint8_t, Shared_key::byte_count> first{0x00, 0x44, 0x32, 0x14, 0xc7, 0x42, 0x54, 0xb6, 0x35, 0xcf, 0x84, 0x65, 0x3a, 0x56, 0xd7, 0xc6};
    EXPECT_EQ(make_key_text(Shared_key{first}), "0123-4567-89AB-CDEF-GHJK-MNPQ-RR");
}

TEST(Invitation, a_key_can_be_typed_in_many_ways)
{
    const std::optional<Shared_key> key = parse_key_text("0123-4567-89AB-CDEF-GHJK-MNPQ-RR");
    ASSERT_TRUE(key.has_value());
    for (const std::string& text : {"0123456789abcdefghjkmnpqrr", " o i23 4567 89ab cdef ghjk mnpq rr\r\n", "OL23--4567-89AB-CDEF-GHJK-MNPQ-RR"}) {
        const std::optional<Shared_key> parsed = parse_key_text(text);
        ASSERT_TRUE(parsed.has_value()) << text;
        EXPECT_TRUE(parsed.value() == key.value()) << text;
    }
}

TEST(Invitation, what_is_no_key_is_refused)
{
    const std::vector<std::string> texts{
        "", "-", "0123", "0123-4567-89AB-CDEF-GHJK-MNPQ-R", "0123-4567-89AB-CDEF-GHJK-MNPQ-RRR", "U123-4567-89AB-CDEF-GHJK-MNPQ-RR",
        "0123-4567-89AB-CDEF-GHJK-MNPQ-RS", // the last two bits are no part of a key
        "0123-4567-89AB-CDEF-GHJK-MNPQ-R\xc3\xa4", std::string(26, '\0'), std::string(100000, '0'), std::string(100000, '-')
    };
    for (const std::string& text : texts) {
        EXPECT_FALSE(parse_key_text(text).has_value()) << text.substr(0, 40);
    }
}

TEST(Invitation, an_invitation_is_read_back_from_its_text)
{
    for (const char* const address : {"192.168.1.5", "game.example.org", "my_pc-2", "2001:db8::1", "::ffff:10.0.0.1", "fe80::1%eth0"}) {
        for (const int port : {1, 34567, 65535}) {
            const Invitation                invitation{.address = address, .port = port, .key = make_key(9)};
            const std::string               text   = make_invitation_text(invitation);
            const std::optional<Invitation> parsed = parse_invitation(text);
            ASSERT_TRUE(parsed.has_value()) << text;
            EXPECT_TRUE(parsed.value() == invitation) << text;
            EXPECT_EQ(text.find('\n'), std::string::npos);
        }
    }
    EXPECT_EQ(
        make_invitation_text(Invitation{.address = "::1", .port = 5, .key = parse_key_text("0123456789ABCDEFGHJKMNPQRR").value()}),
        "power_deluxe [::1]:5 0123-4567-89AB-CDEF-GHJK-MNPQ-RR"
    );
}

TEST(Invitation, an_invitation_can_be_untidy)
{
    const std::optional<Invitation> tidy = parse_invitation("power_deluxe 10.0.0.1:34567 0123-4567-89AB-CDEF-GHJK-MNPQ-RR");
    ASSERT_TRUE(tidy.has_value());
    for (const std::string& text : {
        "\n  Power Deluxe\t10.0.0.1:34567   0123 4567 89ab cdef ghjk mnpq rr \r\n",
        "10.0.0.1:34567 0123456789abcdefghjkmnpqrr"
    }) {
        const std::optional<Invitation> parsed = parse_invitation(text);
        ASSERT_TRUE(parsed.has_value()) << text;
        EXPECT_TRUE(parsed.value() == tidy.value()) << text;
    }
}

TEST(Invitation, what_is_no_invitation_is_refused)
{
    const std::string key = " 0123-4567-89AB-CDEF-GHJK-MNPQ-RR";
    const std::vector<std::string> texts{
        "", " ", "power_deluxe", "power_deluxe power_deluxe", key, "power_deluxe" + key, "10.0.0.1:34567", "10.0.0.1" + key, "10.0.0.1:" + key, ":34567" + key,
        "10.0.0.1:0" + key, "10.0.0.1:65536" + key, "10.0.0.1:-1" + key, "10.0.0.1:+80" + key, "10.0.0.1:80x" + key, "10.0.0.1:99999999999999999999" + key,
        "10.0.0.1:34567 x" + key, "10.0.0.1 :34567" + key, "::1:34567" + key, "[::1]34567" + key, "[]:5" + key, "[10.0.0.1]:5" + key, "[::1:5" + key, "::1]:5" + key,
        "[::g]:5" + key, "[::1%]:5" + key, "[::1%a/b]:5" + key, "[game.example.org]:5" + key, "a/b:5" + key, "http://10.0.0.1:34567" + key, "10.0.0.1;ls:5" + key,
        std::string{"a\0b:5", 5} + key, "\xc3\xb6:5" + key, std::string(254, 'a') + ":5" + key, "10.0.0.1:5" + key + std::string(400, ' '), std::string(100000, '[')
    };
    for (const std::string& text : texts) {
        EXPECT_FALSE(parse_invitation(text).has_value()) << text.substr(0, 60);
    }
    EXPECT_TRUE(parse_invitation("10.0.0.1:5" + key).has_value());
}

TEST(Invitation, one_of_an_open_game_has_no_key)
{
    const Public_address place{.address = "192.168.1.5", .port = 34567};
    EXPECT_EQ(make_open_invitation_text("192.168.1.5", 34567), "power_deluxe 192.168.1.5:34567");
    for (const char* const text : {"power_deluxe 192.168.1.5:34567", " Power Deluxe\t192.168.1.5:34567\r\n", "192.168.1.5:34567"}) {
        EXPECT_TRUE(parse_open_invitation(text) == place) << text;
        EXPECT_FALSE(parse_invitation(text).has_value()) << text;
    }
    for (const char* const text : {"", "power_deluxe", "192.168.1.5", "power_deluxe 192.168.1.5", "power_deluxe 192.168.1.5:0", "power_deluxe 192.168.1.5:34567 0123", "see http://192.168.1.5:34567", "power_deluxe 192.168.1:5"}) {
        EXPECT_FALSE(parse_open_invitation(text).has_value()) << text;
    }
    EXPECT_FALSE(parse_open_invitation("power_deluxe 192.168.1.5:34567 0123-4567-89AB-CDEF-GHJK-MNPQ-RR").has_value());
}

TEST(Public_address, is_a_name_or_an_ipv4_address_with_or_without_a_port)
{
    EXPECT_TRUE(parse_public_address("203.0.113.7") == (Public_address{.address = "203.0.113.7"}));
    EXPECT_TRUE(parse_public_address(" 203.0.113.7:40000\n") == (Public_address{.address = "203.0.113.7", .port = 40000}));
    EXPECT_TRUE(parse_public_address("my-game.example.org") == (Public_address{.address = "my-game.example.org"}));
    EXPECT_TRUE(parse_public_address("game.example.org:1") == (Public_address{.address = "game.example.org", .port = 1}));
    EXPECT_TRUE(parse_public_address("192.168.1.5:65535") == (Public_address{.address = "192.168.1.5", .port = 65535})); // of a VPN
    EXPECT_TRUE(parse_public_address(std::string(253, 'a') + ":65535").has_value());
}

TEST(Public_address, what_an_invitation_could_not_have_is_refused)
{
    const std::vector<std::string> texts{
        "", " ", ":", ":34567", "203.0.113.7:", "203.0.113.7:0", "203.0.113.7:65536", "203.0.113.7:-1", "203.0.113.7:80x", "203.0.113.7:1:2", "203.0.113.7 34567",
        "203.0.113.7 :34567", "203.0.113", "203.0.113.256", "203.0.113.7.", "2030", "::1", "[::1]", "[::1]:34567", "[203.0.113.7]:34567", "[", "]", "[]", "2001:db8::1",
        "http://example.org", "example.org/", "a;b", "user@example.org", "\xc3\xb6.example.org", std::string{"a\0b", 3}, std::string(254, 'a'), std::string(100000, 'a'),
        "power_deluxe 203.0.113.7:34567 0123-4567-89AB-CDEF-GHJK-MNPQ-RR"
    };
    for (const std::string& text : texts) {
        EXPECT_FALSE(parse_public_address(text).has_value()) << text.substr(0, 60);
    }
}

TEST(Host_reach, players_elsewhere_need_an_invitation)
{
    for (const Host_access access : {Host_access::open, Host_access::by_invitation}) {
        EXPECT_EQ(get_required_access(Host_reach::local_network,     access), access);
        EXPECT_EQ(get_required_access(Host_reach::opened_by_router,  access), Host_access::by_invitation);
        EXPECT_EQ(get_required_access(Host_reach::forwarded_by_hand, access), Host_access::by_invitation);
    }
}

class Invited_game : public Session_fixture
{
protected:
    void SetUp() override
    {
        open(Host_settings{.access = Host_access::by_invitation});
    }

    // Tries to join at the port of the host, and waits until the session has ended
    [[nodiscard]] auto get_end_of_join(const std::optional<Shared_key>& key) -> const Client_session&
    {
        clients.push_back(make_client());
        Client_session& client = *clients.back();
        EXPECT_TRUE(client.connect("127.0.0.1", port, "Stranger", Seat_kind::human, key));
        EXPECT_TRUE(poll_until([&client]() -> bool { return client.get_session_state() == Session_state::closed; }));
        return client;
    }
};

TEST_F(Invited_game, each_lobby_has_another_key_and_an_open_one_has_none)
{
    ASSERT_TRUE(host.get_key().has_value());
    const Shared_key first = host.get_key().value();
    host.close();
    open(Host_settings{.access = Host_access::by_invitation});
    ASSERT_TRUE(host.get_key().has_value());
    EXPECT_FALSE(host.get_key().value() == first);
    host.close();
    open(Host_settings{});
    EXPECT_FALSE(host.get_key().has_value());
}

TEST_F(Invited_game, only_the_key_of_the_lobby_lets_a_player_in)
{
    const Client_session& wrong = get_end_of_join(make_key(1));
    EXPECT_EQ(wrong.get_end(), Session_end::connect_failed);
    EXPECT_NE(std::string{wrong.get_end_text()}.find("the address, the port or the key can be wrong"), std::string::npos) << wrong.get_end_text();

    const Client_session& uninvited = get_end_of_join(std::nullopt);
    EXPECT_NE(std::string{uninvited.get_end_text()}.find("can require an invitation"), std::string::npos) << uninvited.get_end_text();
    EXPECT_EQ(host.get_lobby().player_names, std::vector<std::string>{"Host"});

    join("Ann");
    EXPECT_EQ(host.get_lobby().player_names, (std::vector<std::string>{"Host", "Ann"}));
}

TEST_F(Invited_game, a_player_comes_back_to_a_running_game_with_the_key)
{
    join("Ann");
    start(make_random_game_map(Start::with_city), make_random_game_parameters(1, Start::with_city));
    const std::string token = clients[0]->get_token();
    clients[0]->close();
    ASSERT_TRUE(poll_until([this]() -> bool { return host.is_away(1); }));

    Client_session& without_key = *clients.emplace_back(make_client());
    ASSERT_TRUE(without_key.rejoin("127.0.0.1", port, token));
    ASSERT_TRUE(poll_until([&without_key]() -> bool { return without_key.get_session_state() == Session_state::closed; }));
    EXPECT_TRUE(host.is_away(1));

    Client_session& back = add_rejoin(token);
    ASSERT_TRUE(poll_until([this, &back]() -> bool { return (back.get_session_state() == Session_state::playing) && !host.is_away(1); }));
}

TEST_F(Invited_game, a_key_does_not_open_a_game_without_one)
{
    host.close();
    open(Host_settings{});
    EXPECT_EQ(get_end_of_join(make_key(1)).get_end(), Session_end::connect_failed);
    EXPECT_EQ(host.get_lobby().player_names, std::vector<std::string>{"Host"});
    join("Ann");
}

// The agents and observers that a script starts: more than have a place, and none loses its connection before the host answers it
TEST_F(Invited_game, all_places_of_one_address_can_connect_at_once)
{
    const Host_settings settings{};
    const int           count = 2 * (settings.player_limit + settings.waiting_limit_per_address);
    for (int i = 0; i < count; ++i) {
        add_client("Agent " + std::to_string(i));
    }
    for (int i = 0; i < 10 * count; ++i) {
        host.poll(0); // takes the connections while no client goes on with its handshake
    }
    ASSERT_TRUE(
        poll_until(
            [this]() -> bool {
                return std::all_of(
                    clients.begin(), clients.end(),
                    [](const std::unique_ptr<Client_session>& client) -> bool {
                        const Session_state state = client->get_session_state();
                        return (state == Session_state::lobby) || (state == Session_state::closed);
                    }
                );
            }
        )
    );
    for (const std::unique_ptr<Client_session>& client : clients) {
        if (client->get_session_state() == Session_state::closed) {
            EXPECT_EQ(client->get_end(), Session_end::refused) << client->get_player_name() << ": " << client->get_end_text();
        }
    }
}

} // namespace power_deluxe::test
