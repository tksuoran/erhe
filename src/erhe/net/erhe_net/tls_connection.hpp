#pragma once

#include "erhe_net/shared_key.hpp"
#include "erhe_net/tls.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>

using SSL_CTX = struct ssl_ctx_st;
using SSL     = struct ssl_st;

namespace erhe::net {

// Keys and trusted certificates, shared by the connections made with them
class Tls_context
{
public:
    [[nodiscard]] static auto make_server(const Tls_certificate& certificate) -> std::shared_ptr<Tls_context>;
    [[nodiscard]] static auto make_client(const Tls_client_config& config, const std::string& address) -> std::shared_ptr<Tls_context>;

    // Without certificates: the peer must have the same key
    [[nodiscard]] static auto make_server(const Shared_key& key) -> std::shared_ptr<Tls_context>;
    [[nodiscard]] static auto make_client(const Shared_key& key) -> std::shared_ptr<Tls_context>;

    Tls_context(SSL_CTX* context, bool is_server, const std::string& server_name);
    Tls_context(SSL_CTX* context, bool is_server, const Shared_key& key);
    ~Tls_context() noexcept;
    Tls_context(const Tls_context&) = delete;
    auto operator=(const Tls_context&) -> Tls_context& = delete;

    [[nodiscard]] auto get_context    () const -> SSL_CTX*            { return m_context; }
    [[nodiscard]] auto is_server      () const -> bool                { return m_is_server; }
    [[nodiscard]] auto get_server_name() const -> const std::string&  { return m_server_name; }
    [[nodiscard]] auto get_shared_key () const -> const std::optional<Shared_key>& { return m_shared_key; }

private:
    SSL_CTX*                  m_context{nullptr};
    bool                      m_is_server{false};
    std::string               m_server_name;
    std::optional<Shared_key> m_shared_key;
};

enum class Tls_result : unsigned int {
    ok         = 0,
    want_input = 1, // more bytes from the peer are needed
    closed     = 2, // the peer ended the session in order
    failed     = 3
};

// Encrypts and decrypts in memory; Socket moves the encrypted bytes
class Tls_connection
{
public:
    // An unusable context makes every call fail
    explicit Tls_connection(const std::shared_ptr<Tls_context>& context);
    ~Tls_connection() noexcept;
    Tls_connection(const Tls_connection&) = delete;
    auto operator=(const Tls_connection&) -> Tls_connection& = delete;

    [[nodiscard]] auto handshake() -> Tls_result;

    // Encrypted bytes from the peer, then the messages in them
    [[nodiscard]] auto add_input(std::span<const uint8_t> input) -> bool;
    [[nodiscard]] auto read     (std::span<uint8_t> destination, std::size_t& byte_count) -> Tls_result;

    // Messages to the peer, then the encrypted bytes
    [[nodiscard]] auto write            (std::span<const std::byte> data) -> bool;
    void               shutdown         ();
    [[nodiscard]] auto get_output_size  () const -> std::size_t;
    [[nodiscard]] auto take_output      (std::span<uint8_t> destination) -> std::size_t;

    // Upper bound of the encrypted size of one or two writes of byte_count in total
    [[nodiscard]] static auto get_encrypted_size_bound(std::size_t byte_count) -> std::size_t;

private:
    [[nodiscard]] auto get_failure(int result) -> Tls_result;

    std::shared_ptr<Tls_context> m_context;
    SSL*                         m_ssl{nullptr};
};

} // namespace erhe::net
