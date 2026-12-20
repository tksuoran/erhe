#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace erhe::net {

// A secret that both ends of an encrypted connection have (doc/erhe/net.md "Shared key").
// It has no text form here, so that it does not get into a log by accident.
class Shared_key
{
public:
    static constexpr std::size_t byte_count = 16;

    // From the random number generator of the system; a person must not choose a key
    [[nodiscard]] static auto make_random() -> std::optional<Shared_key>;

    explicit Shared_key(std::span<const uint8_t, byte_count> bytes);
    ~Shared_key() noexcept; // clears the memory
    Shared_key(const Shared_key&) = default;
    auto operator=(const Shared_key&) -> Shared_key& = default;

    // Takes the same time wherever the first difference is
    [[nodiscard]] auto operator==(const Shared_key& other) const -> bool;

    [[nodiscard]] auto get_secret_bytes() const -> std::span<const uint8_t, byte_count>;

private:
    std::array<uint8_t, byte_count> m_bytes{};
};

} // namespace erhe::net
