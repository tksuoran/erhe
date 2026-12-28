#include "erhe_net/nat_pmp.hpp"
#include "erhe_net/request_limit.hpp"
#include "erhe_net/udp_exchange.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>

namespace erhe::net {

namespace {

constexpr uint8_t     c_version           = 0;
constexpr uint8_t     c_get_address       = 0;
constexpr uint8_t     c_map_tcp           = 2;
constexpr uint8_t     c_answer_bit        = 128;
constexpr std::size_t c_head_size         = 4;  // version, operation, result
constexpr std::size_t c_address_size      = 12; // of the answers
constexpr std::size_t c_mapping_size      = 16;

// The waits of RFC 6886, of which a router that knows the protocol needs the first
constexpr std::array<std::chrono::milliseconds, 3> c_waits{std::chrono::milliseconds{250}, std::chrono::milliseconds{500}, std::chrono::milliseconds{1000}};

[[nodiscard]] auto get_u16(const std::span<const uint8_t> bytes, const std::size_t offset) -> uint16_t
{
    return static_cast<uint16_t>((bytes[offset] << 8u) | bytes[offset + 1]);
}

[[nodiscard]] auto get_u32(const std::span<const uint8_t> bytes, const std::size_t offset) -> uint32_t
{
    return (static_cast<uint32_t>(get_u16(bytes, offset)) << 16u) | get_u16(bytes, offset + 2);
}

[[nodiscard]] auto get_failure(const uint16_t result) -> Port_mapping_failure
{
    switch (result) {
        case 0:  return Port_mapping_failure::none;
        case 1:  return Port_mapping_failure::no_answer;         // the version is not known
        case 3:  return Port_mapping_failure::no_public_address; // the router itself has no network
        default: return Port_mapping_failure::refused;
    }
}

[[nodiscard]] auto make_map_request(const int port, const int external_port, const uint32_t lease_s) -> std::array<uint8_t, 12>
{
    const auto byte = [](const uint32_t value, const uint32_t shift) -> uint8_t { return static_cast<uint8_t>((value >> shift) & 0xffu); };
    const uint32_t internal = static_cast<uint32_t>(port);
    const uint32_t external = static_cast<uint32_t>(external_port);
    return {
        c_version, c_map_tcp, 0, 0,
        byte(internal, 8), byte(internal, 0),
        byte(external, 8), byte(external, 0),
        byte(lease_s, 24), byte(lease_s, 16), byte(lease_s, 8), byte(lease_s, 0)
    };
}

}

Nat_pmp::Nat_pmp(const Request_limit& limit, const in_addr router, const int router_port)
    : m_limit      {limit}
    , m_router     {router}
    , m_router_port{router_port}
{
}

auto Nat_pmp::exchange(const std::span<const uint8_t> request, const std::span<uint8_t> out_answer) const -> Port_mapping_failure
{
    Udp_exchange            udp{m_limit, m_router};
    std::array<uint8_t, 64> buffer{};
    Port_mapping_failure    failure = Port_mapping_failure::no_answer;
    for (const std::chrono::milliseconds wait : c_waits) {
        if (!udp.send(m_router, m_router_port, request)) {
            return failure;
        }
        const std::chrono::steady_clock::time_point deadline = m_limit.now() + wait;
        for (;;) {
            std::size_t          size   = 0;
            const Receive_result result = udp.receive(deadline, buffer, size);
            if (result == Receive_result::timed_out) {
                break;
            }
            if (result != Receive_result::received) {
                return failure;
            }
            const std::span<const uint8_t> answer{buffer.data(), size};
            if ((size >= c_head_size) && (answer[0] != c_version)) {
                return Port_mapping_failure::no_answer; // the router knows only the protocol that came after this one
            }
            if ((size < c_head_size) || (answer[1] != (request[1] | c_answer_bit))) {
                failure = Port_mapping_failure::bad_answer; // unless a good one follows
                continue;
            }
            const Port_mapping_failure router_failure = get_failure(get_u16(answer, 2));
            if (router_failure != Port_mapping_failure::none) {
                return router_failure;
            }
            const bool is_for_request = (size == out_answer.size()) && ((request[1] == c_get_address) || (get_u16(answer, 8) == get_u16(request, 4)));
            if (!is_for_request) {
                failure = Port_mapping_failure::bad_answer;
                continue;
            }
            std::copy(answer.begin(), answer.end(), out_answer.begin());
            return Port_mapping_failure::none;
        }
    }
    return failure;
}

auto Nat_pmp::get_external_address(in_addr& out_address) const -> Port_mapping_failure
{
    constexpr std::array<uint8_t, 2>    request{c_version, c_get_address};
    std::array<uint8_t, c_address_size> answer{};
    const Port_mapping_failure failure = exchange(request, answer);
    if (failure == Port_mapping_failure::none) {
        out_address.s_addr = htonl(get_u32(answer, 8));
    }
    return failure;
}

auto Nat_pmp::map(const int port, const int preferred_external_port, const uint32_t lease_s, Mapping& out_mapping) const -> Port_mapping_failure
{
    std::array<uint8_t, c_mapping_size> answer{};
    const Port_mapping_failure failure = exchange(make_map_request(port, preferred_external_port, lease_s), answer);
    if (failure != Port_mapping_failure::none) {
        return failure;
    }
    out_mapping = Mapping{.external_port = get_u16(answer, 10), .lease_s = get_u32(answer, 12)};
    return ((out_mapping.external_port == 0) || (out_mapping.lease_s == 0)) ? Port_mapping_failure::bad_answer : Port_mapping_failure::none;
}

auto Nat_pmp::unmap(const int port) const -> Port_mapping_failure
{
    std::array<uint8_t, c_mapping_size> answer{};
    return exchange(make_map_request(port, 0, 0), answer);
}

} // namespace erhe::net
