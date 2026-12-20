#include "erhe_net/tls_connection.hpp"
#include "erhe_net/net_log.hpp"

#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>

#include <fmt/format.h>

#include <algorithm>
#include <string_view>

namespace erhe::net {

namespace {

class Ssl_deleter
{
public:
    void operator()(BIO*            value) const { BIO_free(value); }
    void operator()(EVP_PKEY*       value) const { EVP_PKEY_free(value); }
    void operator()(X509*           value) const { X509_free(value); }
    void operator()(GENERAL_NAMES*  value) const { GENERAL_NAMES_free(value); }
    void operator()(SSL_CTX*        value) const { SSL_CTX_free(value); }
    void operator()(SSL_SESSION*    value) const { SSL_SESSION_free(value); }
};

template <typename T>
using Ssl_ptr = std::unique_ptr<T, Ssl_deleter>;

// Takes every queued error, so that none is blamed on a later call
[[nodiscard]] auto take_errors() -> std::string
{
    std::string result;
    for (unsigned long error = ERR_get_error(); error != 0; error = ERR_get_error()) {
        const char* const reason = ERR_reason_error_string(error);
        result += result.empty() ? "" : ", ";
        result += (reason != nullptr) ? std::string{reason} : fmt::format("error {:x}", error);
    }
    return result.empty() ? "unknown error" : result;
}

[[nodiscard]] auto make_input_bio(const std::string& text) -> Ssl_ptr<BIO>
{
    return Ssl_ptr<BIO>{BIO_new_mem_buf(text.data(), static_cast<int>(text.size()))};
}

[[nodiscard]] auto to_string(BIO* bio) -> std::string
{
    char*      data = nullptr;
    const long size = BIO_get_mem_data(bio, &data);
    return (size > 0) ? std::string{data, static_cast<std::size_t>(size)} : std::string{};
}

[[nodiscard]] auto make_context(const SSL_METHOD* const method) -> Ssl_ptr<SSL_CTX>
{
    Ssl_ptr<SSL_CTX> context{SSL_CTX_new(method)};
    if (!context || (SSL_CTX_set_min_proto_version(context.get(), TLS1_3_VERSION) != 1)) {
        log_net->error("TLS context creation failed: {}", take_errors());
        return {};
    }
    return context;
}

// fe80::1%eth0 -> fe80::1; certificates carry no interface
[[nodiscard]] auto strip_interface(const std::string& address) -> std::string
{
    return address.substr(0, address.find('%'));
}

[[nodiscard]] auto use_certificate(SSL_CTX* const context, const Tls_certificate& certificate) -> bool
{
    const Ssl_ptr<BIO>  certificate_bio = make_input_bio(certificate.certificate);
    const Ssl_ptr<BIO>  private_key_bio = make_input_bio(certificate.private_key);
    const Ssl_ptr<X509> own_certificate{PEM_read_bio_X509(certificate_bio.get(), nullptr, nullptr, nullptr)};
    if (!own_certificate || (SSL_CTX_use_certificate(context, own_certificate.get()) != 1)) {
        return false;
    }
    for (;;) {
        Ssl_ptr<X509> intermediate{PEM_read_bio_X509(certificate_bio.get(), nullptr, nullptr, nullptr)};
        if (!intermediate) {
            break;
        }
        if (SSL_CTX_add0_chain_cert(context, intermediate.get()) != 1) {
            return false;
        }
        static_cast<void>(intermediate.release()); // the context owns it
    }
    ERR_clear_error(); // the end of the text is reported as an error

    // The callback keeps OpenSSL from asking for the password of an encrypted key on the terminal
    pem_password_cb* const  no_password = [](char*, int, int, void*) -> int { return -1; };
    const Ssl_ptr<EVP_PKEY> private_key{PEM_read_bio_PrivateKey(private_key_bio.get(), nullptr, no_password, nullptr)};
    return
        private_key &&
        (SSL_CTX_use_PrivateKey   (context, private_key.get()) == 1) &&
        (SSL_CTX_check_private_key(context) == 1);
}

[[nodiscard]] auto add_trusted_certificates(SSL_CTX* const context, const std::string& certificates) -> bool
{
    const Ssl_ptr<BIO> bio   = make_input_bio(certificates);
    X509_STORE* const  store = SSL_CTX_get_cert_store(context);
    std::size_t        count = 0;
    for (;;) {
        const Ssl_ptr<X509> certificate{PEM_read_bio_X509(bio.get(), nullptr, nullptr, nullptr)};
        if (!certificate) {
            break;
        }
        if (X509_STORE_add_cert(store, certificate.get()) != 1) {
            return false;
        }
        ++count;
    }
    // Trust exactly what is listed, a server certificate that is not an authority included
    X509_STORE_set_flags(store, X509_V_FLAG_PARTIAL_CHAIN);
    return count > 0;
}

// Sessions are never resumed
void disable_resumption(SSL_CTX* const context)
{
    SSL_CTX_set_num_tickets(context, 0);
    SSL_CTX_set_session_cache_mode(context, SSL_SESS_CACHE_OFF);
}

constexpr std::string_view c_shared_key_identity{"erhe"}; // is sent in the clear, so it tells nothing of the key
constexpr const char*      c_shared_key_cipher = "TLS_AES_128_GCM_SHA256";

// TLS takes a shared key in the form of an earlier session. A new one for each use: OpenSSL changes it.
[[nodiscard]] auto make_shared_key_session(SSL* const ssl) -> Ssl_ptr<SSL_SESSION>
{
    const Tls_context* const context = static_cast<const Tls_context*>(SSL_CTX_get_app_data(SSL_get_SSL_CTX(ssl)));
    const STACK_OF(SSL_CIPHER)* const ciphers = SSL_get_ciphers(ssl);
    const SSL_CIPHER*                 cipher  = nullptr;
    for (int i = 0; i < sk_SSL_CIPHER_num(ciphers); ++i) {
        const SSL_CIPHER* const candidate = sk_SSL_CIPHER_value(ciphers, i);
        if (std::string_view{SSL_CIPHER_get_name(candidate)} == c_shared_key_cipher) {
            cipher = candidate;
        }
    }
    if ((context == nullptr) || !context->get_shared_key().has_value() || (cipher == nullptr)) {
        return {};
    }
    const std::span<const uint8_t, Shared_key::byte_count> key = context->get_shared_key().value().get_secret_bytes();
    Ssl_ptr<SSL_SESSION> session{SSL_SESSION_new()};
    const bool is_ok =
        session &&
        (SSL_SESSION_set1_master_key     (session.get(), key.data(), key.size()) == 1) &&
        (SSL_SESSION_set_cipher          (session.get(), cipher) == 1) &&
        (SSL_SESSION_set_protocol_version(session.get(), TLS1_3_VERSION) == 1);
    return is_ok ? std::move(session) : Ssl_ptr<SSL_SESSION>{};
}

// Offers the key to the server
auto use_shared_key(SSL* const ssl, const EVP_MD* const digest, const unsigned char** const identity, std::size_t* const identity_length, SSL_SESSION** const session) -> int
{
    *identity        = nullptr;
    *identity_length = 0;
    *session         = nullptr;
    if ((digest != nullptr) && (EVP_MD_is_a(digest, "SHA256") != 1)) {
        return 1; // no key fits, so the handshake fails
    }
    *session = make_shared_key_session(ssl).release();
    if (*session == nullptr) {
        return 0;
    }
    *identity        = reinterpret_cast<const unsigned char*>(c_shared_key_identity.data());
    *identity_length = c_shared_key_identity.size();
    return 1;
}

// Finds the key that a client names; without one the server has nothing to go on with, since it has no certificate
auto find_shared_key(SSL* const ssl, const unsigned char* const identity, const std::size_t identity_length, SSL_SESSION** const session) -> int
{
    *session = nullptr;
    if (std::string_view{reinterpret_cast<const char*>(identity), identity_length} != c_shared_key_identity) {
        return 1;
    }
    *session = make_shared_key_session(ssl).release();
    return (*session != nullptr) ? 1 : 0;
}

auto refuse_certificate(X509_STORE_CTX* const store_context, void*) -> int
{
    X509_STORE_CTX_set_error(store_context, X509_V_ERR_CERT_REJECTED);
    return 0;
}

// OpenSSL allows a key exchange without Diffie-Hellman, and early data, only when asked to
[[nodiscard]] auto make_shared_key_context(const SSL_METHOD* const method) -> Ssl_ptr<SSL_CTX>
{
    Ssl_ptr<SSL_CTX> context = make_context(method);
    if (!context) {
        return {};
    }
    if (SSL_CTX_set_ciphersuites(context.get(), c_shared_key_cipher) != 1) {
        log_net->error("TLS context creation failed: {}", take_errors());
        return {};
    }
    disable_resumption(context.get());
    return context;
}

}

auto Tls_context::make_server(const Tls_certificate& certificate) -> std::shared_ptr<Tls_context>
{
    Ssl_ptr<SSL_CTX> context = make_context(TLS_server_method());
    if (!context) {
        return {};
    }
    if (!use_certificate(context.get(), certificate)) {
        log_net->error("The TLS certificate or its private key is not usable: {}", take_errors());
        return {};
    }
    disable_resumption(context.get());
    return std::make_shared<Tls_context>(context.release(), true, std::string{});
}

auto Tls_context::make_client(const Tls_client_config& config, const std::string& address) -> std::shared_ptr<Tls_context>
{
    Ssl_ptr<SSL_CTX> context = make_context(TLS_client_method());
    if (!context) {
        return {};
    }
    if (!add_trusted_certificates(context.get(), config.trusted_certificates)) {
        log_net->error("No usable trusted TLS certificate: {}", take_errors());
        return {};
    }
    ERR_clear_error(); // the end of the text is reported as an error
    SSL_CTX_set_verify(context.get(), SSL_VERIFY_PEER, nullptr);
    return std::make_shared<Tls_context>(
        context.release(), false, strip_interface(config.server_name.empty() ? address : config.server_name)
    );
}

auto Tls_context::make_server(const Shared_key& key) -> std::shared_ptr<Tls_context>
{
    Ssl_ptr<SSL_CTX> context = make_shared_key_context(TLS_server_method());
    if (!context) {
        return {};
    }
    SSL_CTX_set_psk_find_session_callback(context.get(), find_shared_key);
    return std::make_shared<Tls_context>(context.release(), true, key);
}

auto Tls_context::make_client(const Shared_key& key) -> std::shared_ptr<Tls_context>
{
    Ssl_ptr<SSL_CTX> context = make_shared_key_context(TLS_client_method());
    if (!context) {
        return {};
    }
    SSL_CTX_set_psk_use_session_callback(context.get(), use_shared_key);
    // A server that passes over the key answers with a certificate: none is good enough
    SSL_CTX_set_verify(context.get(), SSL_VERIFY_PEER, nullptr);
    SSL_CTX_set_cert_verify_callback(context.get(), refuse_certificate, nullptr);
    return std::make_shared<Tls_context>(context.release(), false, key);
}

Tls_context::Tls_context(SSL_CTX* const context, const bool is_server, const std::string& server_name)
    : m_context    {context}
    , m_is_server  {is_server}
    , m_server_name{server_name}
{
}

Tls_context::Tls_context(SSL_CTX* const context, const bool is_server, const Shared_key& key)
    : m_context   {context}
    , m_is_server {is_server}
    , m_shared_key{key}
{
    SSL_CTX_set_app_data(m_context, this); // for the callbacks
}

Tls_context::~Tls_context() noexcept
{
    SSL_CTX_free(m_context);
}

Tls_connection::Tls_connection(const std::shared_ptr<Tls_context>& context)
    : m_context{context}
{
    SSL* const ssl    = SSL_new(context->get_context());
    BIO* const input  = BIO_new(BIO_s_mem());
    BIO* const output = BIO_new(BIO_s_mem());
    if ((ssl == nullptr) || (input == nullptr) || (output == nullptr)) {
        log_net->error("TLS connection creation failed: {}", take_errors());
        SSL_free(ssl);
        BIO_free(input);
        BIO_free(output);
        return;
    }
    SSL_set_bio(ssl, input, output); // owns both
    if (context->is_server()) {
        SSL_set_accept_state(ssl);
    } else {
        SSL_set_connect_state(ssl);
    }
    if (!context->is_server() && !context->get_shared_key().has_value()) {
        const char* const        server_name = context->get_server_name().c_str();
        X509_VERIFY_PARAM* const parameters  = SSL_get0_param(ssl);
        bool                     is_ok       = (X509_VERIFY_PARAM_set1_ip_asc(parameters, server_name) == 1);
        if (!is_ok) {
            is_ok =
                !context->get_server_name().empty() &&
                (X509_VERIFY_PARAM_set1_host(parameters, server_name, 0) == 1) &&
                (SSL_set_tlsext_host_name(ssl, server_name) == 1);
        }
        ERR_clear_error();
        if (!is_ok) {
            // Without a name any certificate of the authority would pass
            log_net->error("'{}' is not usable as the TLS server name", server_name);
            SSL_free(ssl);
            return;
        }
    }
    m_ssl = ssl;
}

Tls_connection::~Tls_connection() noexcept
{
    SSL_free(m_ssl);
}

auto Tls_connection::get_failure(const int result) -> Tls_result
{
    switch (SSL_get_error(m_ssl, result)) {
        case SSL_ERROR_WANT_READ: {
            return Tls_result::want_input;
        }
        case SSL_ERROR_ZERO_RETURN: {
            return Tls_result::closed;
        }
        default: {
            const long verify_result = SSL_get_verify_result(m_ssl);
            log_net->warn(
                "TLS error: {}{}{}",
                take_errors(),
                (verify_result != X509_V_OK) ? ": " : "",
                (verify_result != X509_V_OK) ? X509_verify_cert_error_string(verify_result) : ""
            );
            return Tls_result::failed;
        }
    }
}

auto Tls_connection::handshake() -> Tls_result
{
    if (m_ssl == nullptr) {
        return Tls_result::failed;
    }
    ERR_clear_error();
    const int result = SSL_do_handshake(m_ssl);
    if (result != 1) {
        return get_failure(result);
    }
    // With a shared key nothing else may have proved who the peer is
    if (m_context->get_shared_key().has_value() && (SSL_session_reused(m_ssl) != 1)) {
        log_net->error("The TLS handshake did not use the shared key");
        return Tls_result::failed;
    }
    return Tls_result::ok;
}

auto Tls_connection::add_input(const std::span<const uint8_t> input) -> bool
{
    if (m_ssl == nullptr) {
        return false;
    }
    std::size_t written = 0;
    return (BIO_write_ex(SSL_get_rbio(m_ssl), input.data(), input.size(), &written) == 1) && (written == input.size());
}

auto Tls_connection::read(const std::span<uint8_t> destination, std::size_t& byte_count) -> Tls_result
{
    byte_count = 0;
    if (m_ssl == nullptr) {
        return Tls_result::failed;
    }
    ERR_clear_error();
    const int result = SSL_read_ex(m_ssl, destination.data(), destination.size(), &byte_count);
    return (result == 1) ? Tls_result::ok : get_failure(result);
}

auto Tls_connection::write(const std::span<const std::byte> data) -> bool
{
    if (m_ssl == nullptr) {
        return false;
    }
    if (data.empty()) {
        return true;
    }
    ERR_clear_error();
    std::size_t written = 0;
    const int   result  = SSL_write_ex(m_ssl, data.data(), data.size(), &written);
    if ((result != 1) || (written != data.size())) {
        static_cast<void>(get_failure(result));
        return false;
    }
    return true;
}

void Tls_connection::shutdown()
{
    if (m_ssl != nullptr) {
        ERR_clear_error();
        SSL_shutdown(m_ssl);
        ERR_clear_error();
    }
}

auto Tls_connection::get_output_size() const -> std::size_t
{
    return (m_ssl != nullptr) ? BIO_ctrl_pending(SSL_get_wbio(m_ssl)) : 0;
}

auto Tls_connection::take_output(const std::span<uint8_t> destination) -> std::size_t
{
    std::size_t byte_count = 0;
    if (get_output_size() > 0) {
        BIO_read_ex(SSL_get_wbio(m_ssl), destination.data(), destination.size(), &byte_count);
    }
    return byte_count;
}

auto Tls_connection::get_encrypted_size_bound(const std::size_t byte_count) -> std::size_t
{
    // A record holds up to 16 KiB and adds 22 bytes
    constexpr std::size_t record_size     = SSL3_RT_MAX_PLAIN_LENGTH;
    constexpr std::size_t record_overhead = 64;
    return byte_count + (((byte_count / record_size) + 3) * record_overhead);
}

auto make_self_signed_certificate(const std::span<const std::string> names, const int valid_days) -> std::optional<Tls_certificate>
{
    if (names.empty() || (valid_days <= 0)) {
        log_net->error("A TLS certificate needs a name and a validity of at least one day");
        return {};
    }

    ERR_clear_error();
    const Ssl_ptr<GENERAL_NAMES> alternative_names{GENERAL_NAMES_new()};
    for (const std::string& name : names) {
        GENERAL_NAME* const general_name = GENERAL_NAME_new();
        ASN1_OCTET_STRING*  ip_address   = a2i_IPADDRESS(strip_interface(name).c_str());
        if (ip_address != nullptr) {
            GENERAL_NAME_set0_value(general_name, GEN_IPADD, ip_address);
        } else {
            ASN1_IA5STRING* const host_name = ASN1_IA5STRING_new();
            ASN1_STRING_set(host_name, name.data(), static_cast<int>(name.size()));
            GENERAL_NAME_set0_value(general_name, GEN_DNS, host_name);
        }
        sk_GENERAL_NAME_push(alternative_names.get(), general_name);
    }

    const Ssl_ptr<EVP_PKEY> key        {EVP_EC_gen("P-256")};
    const Ssl_ptr<X509>     certificate{X509_new()};
    uint64_t                serial{0};
    if (!key || !certificate || (RAND_bytes(reinterpret_cast<unsigned char*>(&serial), sizeof(serial)) != 1)) {
        log_net->error("TLS certificate creation failed: {}", take_errors());
        return {};
    }
    serial = (serial >> 1) | 1; // positive and not zero

    BASIC_CONSTRAINTS     constraints{}; // not an authority
    X509_NAME* const      subject     = X509_get_subject_name(certificate.get());
    const std::string     common_name = names.front().substr(0, 64); // the limit of the field
    constexpr long        seconds_per_hour = 60 * 60;
    const bool is_ok =
        (X509_set_version(certificate.get(), X509_VERSION_3) == 1) &&
        (ASN1_INTEGER_set_uint64(X509_get_serialNumber(certificate.get()), serial) == 1) &&
        // An hour of tolerance for clocks that differ
        (X509_gmtime_adj(X509_getm_notBefore(certificate.get()), -seconds_per_hour) != nullptr) &&
        (X509_time_adj_ex(X509_getm_notAfter(certificate.get()), valid_days, 0, nullptr) != nullptr) &&
        (X509_set_pubkey(certificate.get(), key.get()) == 1) &&
        (X509_NAME_add_entry_by_txt(subject, "CN", MBSTRING_UTF8, reinterpret_cast<const unsigned char*>(common_name.c_str()), -1, -1, 0) == 1) &&
        (X509_set_issuer_name(certificate.get(), subject) == 1) &&
        (X509_add1_ext_i2d(certificate.get(), NID_basic_constraints, &constraints, 1, 0) == 1) &&
        (X509_add1_ext_i2d(certificate.get(), NID_subject_alt_name, alternative_names.get(), 0, 0) == 1) &&
        (X509_sign(certificate.get(), key.get(), EVP_sha256()) > 0);
    const Ssl_ptr<BIO> certificate_bio{BIO_new(BIO_s_mem())};
    const Ssl_ptr<BIO> private_key_bio{BIO_new(BIO_s_mem())};
    if (
        !is_ok ||
        (PEM_write_bio_X509      (certificate_bio.get(), certificate.get()) != 1) ||
        (PEM_write_bio_PrivateKey(private_key_bio.get(), key.get(), nullptr, nullptr, 0, nullptr, nullptr) != 1)
    ) {
        log_net->error("TLS certificate creation failed: {}", take_errors());
        return {};
    }
    return Tls_certificate{
        .certificate = to_string(certificate_bio.get()),
        .private_key = to_string(private_key_bio.get())
    };
}

} // namespace erhe::net
