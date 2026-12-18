#include "erhe_net/connection.hpp"
#include "erhe_net/tls_connection.hpp"

#include <gtest/gtest.h>

#include <array>
#include <string>
#include <vector>

using namespace erhe::net;

namespace {

// Moves the encrypted bytes between two ends in memory
class Tls_pair : public testing::Test
{
protected:
    void SetUp() override
    {
        const std::array<std::string, 1>     names{"erhe.test"};
        const std::optional<Tls_certificate> certificate = make_self_signed_certificate(names, 1);
        ASSERT_TRUE(certificate.has_value());
        const std::shared_ptr<Tls_context> server_context = Tls_context::make_server(certificate.value());
        const std::shared_ptr<Tls_context> client_context = Tls_context::make_client(
            Tls_client_config{.trusted_certificates = certificate->certificate, .server_name = {}}, "erhe.test"
        );
        ASSERT_TRUE(server_context && client_context);
        m_server = std::make_unique<Tls_connection>(server_context);
        m_client = std::make_unique<Tls_connection>(client_context);

        Tls_result client_result = Tls_result::want_input;
        Tls_result server_result = Tls_result::want_input;
        for (int i = 0; (i < 5) && ((client_result != Tls_result::ok) || (server_result != Tls_result::ok)); ++i) {
            client_result = m_client->handshake();
            ASSERT_TRUE(m_server->add_input(take_output(*m_client)));
            server_result = m_server->handshake();
            ASSERT_TRUE(m_client->add_input(take_output(*m_server)));
        }
        ASSERT_EQ(client_result, Tls_result::ok);
        ASSERT_EQ(server_result, Tls_result::ok);
    }

    static auto take_output(Tls_connection& connection) -> std::vector<uint8_t>
    {
        std::vector<uint8_t> output(connection.get_output_size());
        EXPECT_EQ(connection.take_output(output), output.size());
        return output;
    }

    std::unique_ptr<Tls_connection> m_server;
    std::unique_ptr<Tls_connection> m_client;
};

}

TEST_F(Tls_pair, the_message_is_not_readable_on_the_way)
{
    const std::string message = "the secret message";
    ASSERT_TRUE(m_client->write(to_bytes(message)));
    const std::vector<uint8_t> encrypted = take_output(*m_client);
    EXPECT_EQ(std::string(encrypted.begin(), encrypted.end()).find("secret"), std::string::npos);

    ASSERT_TRUE(m_server->add_input(encrypted));
    std::array<uint8_t, 100> received  {};
    std::size_t              byte_count{0};
    ASSERT_EQ(m_server->read(received, byte_count), Tls_result::ok);
    EXPECT_EQ(std::string(received.begin(), received.begin() + byte_count), message);
    EXPECT_EQ(m_server->read(received, byte_count), Tls_result::want_input);
}

TEST_F(Tls_pair, a_changed_message_is_refused)
{
    ASSERT_TRUE(m_client->write(to_bytes("pay 10")));
    std::vector<uint8_t> encrypted = take_output(*m_client);
    encrypted.back() ^= 1;
    ASSERT_TRUE(m_server->add_input(encrypted));
    std::array<uint8_t, 100> received  {};
    std::size_t              byte_count{0};
    EXPECT_EQ(m_server->read(received, byte_count), Tls_result::failed);
    EXPECT_EQ(byte_count, 0u);
}

TEST_F(Tls_pair, the_size_bound_holds)
{
    for (const std::size_t size : {std::size_t{1}, std::size_t{16 * 1024}, std::size_t{16 * 1024 + 1}, std::size_t{4 * 1024 * 1024}}) {
        const std::string message(size, 'x');
        ASSERT_TRUE(m_client->write(to_bytes("12345678"))); // the packet header is a write of its own
        ASSERT_TRUE(m_client->write(to_bytes(message)));
        EXPECT_LE(take_output(*m_client).size(), Tls_connection::get_encrypted_size_bound(8 + size));
    }
}
