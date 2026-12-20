#include "erhe_net/client.hpp"
#include "erhe_net/server.hpp"
#include "erhe_net/tls_connection.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace erhe::net;

namespace {

[[nodiscard]] auto make_key(const uint8_t first_byte) -> Shared_key
{
    std::array<uint8_t, Shared_key::byte_count> bytes{};
    bytes[0] = first_byte;
    return Shared_key{bytes};
}

[[nodiscard]] auto take_output(Tls_connection& connection) -> std::vector<uint8_t>
{
    std::vector<uint8_t> output(connection.get_output_size());
    EXPECT_EQ(connection.take_output(output), output.size());
    return output;
}

class Handshake
{
public:
    Tls_result           client{Tls_result::want_input};
    Tls_result           server{Tls_result::want_input};
    std::vector<uint8_t> traffic;
};

// In memory, until both ends are done or one has failed
[[nodiscard]] auto shake_hands(const std::shared_ptr<Tls_context>& client_context, const std::shared_ptr<Tls_context>& server_context) -> Handshake
{
    Tls_connection client{client_context};
    Tls_connection server{server_context};
    Handshake      result;
    const auto move_output = [&result](Tls_connection& from, Tls_connection& to) -> void {
        const std::vector<uint8_t> output = take_output(from);
        result.traffic.insert(result.traffic.end(), output.begin(), output.end());
        EXPECT_TRUE(output.empty() || to.add_input(output));
    };
    for (int i = 0; i < 5; ++i) {
        if (result.client == Tls_result::want_input) {
            result.client = client.handshake();
        }
        move_output(client, server);
        if (result.server == Tls_result::want_input) {
            result.server = server.handshake();
        }
        move_output(server, client);
    }
    return result;
}

[[nodiscard]] auto get_certificate() -> const Tls_certificate&
{
    static const Tls_certificate certificate = []() -> Tls_certificate {
        const std::array<std::string, 1> names{"127.0.0.1"};
        return make_self_signed_certificate(names, 1).value_or(Tls_certificate{});
    }();
    return certificate;
}

}

TEST(Shared_key, random_keys_differ_and_compare)
{
    const std::optional<Shared_key> a = Shared_key::make_random();
    const std::optional<Shared_key> b = Shared_key::make_random();
    ASSERT_TRUE(a.has_value() && b.has_value());
    EXPECT_TRUE (a.value() == Shared_key{a.value()});
    EXPECT_FALSE(a.value() == b.value());
    EXPECT_FALSE(make_key(1) == make_key(2));
}

TEST(Shared_key, the_same_key_makes_a_connection)
{
    const Shared_key key    = make_key(1);
    const Handshake  result = shake_hands(Tls_context::make_client(key), Tls_context::make_server(key));
    EXPECT_EQ(result.client, Tls_result::ok);
    EXPECT_EQ(result.server, Tls_result::ok);
    const std::span<const uint8_t, Shared_key::byte_count> bytes = key.get_secret_bytes();
    EXPECT_EQ(std::search(result.traffic.begin(), result.traffic.end(), bytes.begin(), bytes.end()), result.traffic.end());
}

TEST(Shared_key, a_wrong_key_fails_at_both_ends)
{
    const Handshake result = shake_hands(Tls_context::make_client(make_key(1)), Tls_context::make_server(make_key(2)));
    EXPECT_EQ(result.client, Tls_result::failed);
    EXPECT_EQ(result.server, Tls_result::failed);
}

// The certificate is valid: it is the key that the server does not have
TEST(Shared_key, a_client_with_a_key_takes_no_certificate)
{
    const Handshake result = shake_hands(Tls_context::make_client(make_key(1)), Tls_context::make_server(get_certificate()));
    EXPECT_EQ(result.client, Tls_result::failed);
    EXPECT_NE(result.server, Tls_result::ok);
}

TEST(Shared_key, a_server_with_a_key_takes_no_client_without_it)
{
    const Tls_client_config config{.trusted_certificates = get_certificate().certificate, .server_name = {}};
    const Handshake         result = shake_hands(Tls_context::make_client(config, "127.0.0.1"), Tls_context::make_server(make_key(1)));
    EXPECT_EQ(result.client, Tls_result::failed);
    EXPECT_EQ(result.server, Tls_result::failed);
}
