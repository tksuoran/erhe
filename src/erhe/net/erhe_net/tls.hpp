#pragma once

#include <optional>
#include <span>
#include <string>

namespace erhe::net {

// Both in PEM format. The private key identifies the server: keep it secret.
class Tls_certificate
{
public:
    std::string certificate; // a certificate chain starts with the server's own certificate
    std::string private_key;
};

class Tls_client_config
{
public:
    // PEM: certificate authorities, or the self-signed certificate of the server itself.
    // There is no default: the certificates of the system are not used.
    std::string trusted_certificates;

    // The name the server's certificate must carry; empty: the address given to connect()
    std::string server_name;
};

// names: the host names and IP addresses clients connect to
[[nodiscard]] auto make_self_signed_certificate(std::span<const std::string> names, int valid_days) -> std::optional<Tls_certificate>;

} // namespace erhe::net
