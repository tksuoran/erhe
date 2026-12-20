#include "erhe_net/shared_key.hpp"
#include "erhe_net/net_log.hpp"

#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/rand.h>

#include <algorithm>

namespace erhe::net {

auto Shared_key::make_random() -> std::optional<Shared_key>
{
    std::array<uint8_t, byte_count> bytes{};
    if (RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1) {
        ERR_clear_error();
        log_net->error("The system gave no random bytes for a key");
        return {};
    }
    const std::optional<Shared_key> key{Shared_key{bytes}};
    OPENSSL_cleanse(bytes.data(), bytes.size());
    return key;
}

Shared_key::Shared_key(const std::span<const uint8_t, byte_count> bytes)
{
    std::copy(bytes.begin(), bytes.end(), m_bytes.begin());
}

Shared_key::~Shared_key() noexcept
{
    OPENSSL_cleanse(m_bytes.data(), m_bytes.size());
}

auto Shared_key::operator==(const Shared_key& other) const -> bool
{
    return CRYPTO_memcmp(m_bytes.data(), other.m_bytes.data(), m_bytes.size()) == 0;
}

auto Shared_key::get_secret_bytes() const -> std::span<const uint8_t, byte_count>
{
    return m_bytes;
}

} // namespace erhe::net
