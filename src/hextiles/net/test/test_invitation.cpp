#include "session_fixture.hpp"

#include "invitation.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace hextiles::test {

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
        "hextiles [::1]:5 0123-4567-89AB-CDEF-GHJK-MNPQ-RR"
    );
}

TEST(Invitation, an_invitation_can_be_untidy)
{
    const std::optional<Invitation> tidy = parse_invitation("hextiles 10.0.0.1:34567 0123-4567-89AB-CDEF-GHJK-MNPQ-RR");
    ASSERT_TRUE(tidy.has_value());
    for (const std::string& text : {
        "\n  Hextiles\t10.0.0.1:34567   0123 4567 89ab cdef ghjk mnpq rr \r\n",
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
        "", " ", "hextiles", "hextiles hextiles", key, "hextiles" + key, "10.0.0.1:34567", "10.0.0.1" + key, "10.0.0.1:" + key, ":34567" + key,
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

} // namespace hextiles::test
