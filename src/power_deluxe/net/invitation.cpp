#include "invitation.hpp"

#include "erhe_net/local_address.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <system_error>
#include <utility>

namespace power_deluxe {

namespace {

constexpr std::string_view c_digits            = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
constexpr std::string_view c_word              = "power_deluxe";
constexpr std::string_view c_space             = " \t\r\n";
constexpr int              bits_per_digit      = 5;
constexpr std::size_t      digits_per_group    = 4;
constexpr std::size_t      max_address_length  = 253; // of a host name
constexpr std::size_t      max_port_length     = 5;
constexpr int              max_port            = 65535;

// Independent of the locale
[[nodiscard]] auto is_digit (const char c) -> bool { return (c >= '0') && (c <= '9'); }
[[nodiscard]] auto to_upper (const char c) -> char { return ((c >= 'a') && (c <= 'z')) ? static_cast<char>(c - 'a' + 'A') : c; }
[[nodiscard]] auto is_letter(const char c) -> bool { return (to_upper(c) >= 'A') && (to_upper(c) <= 'Z'); }

[[nodiscard]] auto find_digit(const char c) -> std::optional<uint32_t>
{
    char digit = to_upper(c);
    if (digit == 'O') {
        digit = '0';
    } else if ((digit == 'I') || (digit == 'L')) {
        digit = '1';
    }
    const std::size_t value = c_digits.find(digit);
    return (value != std::string_view::npos) ? std::optional<uint32_t>{static_cast<uint32_t>(value)} : std::nullopt;
}

[[nodiscard]] auto trim(const std::string_view text) -> std::string_view
{
    const std::size_t first = text.find_first_not_of(c_space);
    return (first == std::string_view::npos) ? std::string_view{} : text.substr(first, text.find_last_not_of(c_space) + 1 - first);
}

// Removes the first word from the text
[[nodiscard]] auto take_word(std::string_view& text) -> std::string_view
{
    const std::string_view word = text.substr(0, text.find_first_of(c_space));
    text = trim(text.substr(word.size()));
    return word;
}

[[nodiscard]] auto is_program_word(const std::string_view word) -> bool
{
    return std::equal(word.begin(), word.end(), c_word.begin(), c_word.end(), [](const char a, const char b) -> bool { return to_upper(a) == to_upper(b); });
}

[[nodiscard]] auto is_host_name(const std::string_view address) -> bool
{
    return
        !address.empty() &&
        std::all_of(address.begin(), address.end(), [](const char c) -> bool { return is_digit(c) || is_letter(c) || (c == '.') || (c == '-') || (c == '_'); });
}

[[nodiscard]] auto is_ipv6_address(const std::string_view address) -> bool
{
    const std::string_view number      = address.substr(0, address.find('%')); // the name of an interface can follow
    const std::string_view interface_name = address.substr(std::min(number.size() + 1, address.size()));
    const bool             is_number   = std::all_of(
        number.begin(), number.end(),
        [](const char c) -> bool { return is_digit(c) || ((to_upper(c) >= 'A') && (to_upper(c) <= 'F')) || (c == ':') || (c == '.'); }
    );
    const bool has_interface = number.size() < address.size();
    return is_number && (std::count(number.begin(), number.end(), ':') >= 2) && (!has_interface || is_host_name(interface_name));
}

[[nodiscard]] auto parse_port(const std::string_view text) -> std::optional<int>
{
    if (text.empty() || (text.size() > max_port_length) || !std::all_of(text.begin(), text.end(), is_digit)) {
        return std::nullopt;
    }
    int                          port   = 0;
    const std::from_chars_result result = std::from_chars(text.data(), text.data() + text.size(), port);
    return ((result.ec == std::errc{}) && (port >= 1) && (port <= max_port)) ? std::optional<int>{port} : std::nullopt;
}

class Place
{
public:
    std::string_view   address; // without brackets
    std::optional<int> port;
    bool               is_ipv6{false};
};

// "<address>" or "<address>:<port>", an IPv6 address in brackets
[[nodiscard]] auto parse_place(const std::string_view text) -> std::optional<Place>
{
    Place             place;
    const bool        has_brackets = text.starts_with('[');
    const std::size_t end          = std::min(text.find(has_brackets ? ']' : ':'), text.size());
    std::string_view  rest         = text.substr(end);
    place.is_ipv6 = has_brackets;
    place.address = text.substr(0, end);
    if (has_brackets) {
        if (rest.empty()) {
            return std::nullopt;
        }
        place.address.remove_prefix(1);
        rest         .remove_prefix(1);
    }
    if ((place.address.size() > max_address_length) || !(has_brackets ? is_ipv6_address(place.address) : is_host_name(place.address))) {
        return std::nullopt;
    }
    if (!rest.empty()) {
        place.port = rest.starts_with(':') ? parse_port(rest.substr(1)) : std::nullopt;
        if (!place.port.has_value()) {
            return std::nullopt;
        }
    }
    return place;
}

}

auto get_required_access(const Host_reach reach, const Host_access access) -> Host_access
{
    return (reach == Host_reach::local_network) ? access : Host_access::by_invitation;
}

auto parse_public_address(const std::string_view text) -> std::optional<Public_address>
{
    if (text.size() > max_invitation_length) {
        return std::nullopt;
    }
    const std::optional<Place> place = parse_place(trim(text));
    if (!place.has_value() || place.value().is_ipv6) {
        return std::nullopt;
    }
    std::string address{place.value().address};
    const bool  is_number = address.find_first_not_of("0123456789.") == std::string::npos;
    if (is_number && (erhe::net::get_ipv4_scope(address) == erhe::net::Ipv4_scope::not_ipv4)) { // a typing error, not a name
        return std::nullopt;
    }
    return Public_address{.address = std::move(address), .port = place.value().port};
}

auto make_key_text(const erhe::net::Shared_key& key) -> std::string
{
    std::string text;
    uint32_t    bits        = 0;
    int         bit_count   = 0;
    std::size_t digit_count = 0;
    const auto  add_digit   = [&text, &digit_count](const uint32_t value) -> void {
        if ((digit_count > 0) && ((digit_count % digits_per_group) == 0)) {
            text += '-';
        }
        text += c_digits[value & 31u];
        ++digit_count;
    };
    for (const uint8_t byte : key.get_secret_bytes()) {
        bits       = (bits << 8u) | byte;
        bit_count += 8;
        while (bit_count >= bits_per_digit) {
            bit_count -= bits_per_digit;
            add_digit(bits >> static_cast<uint32_t>(bit_count));
        }
    }
    add_digit(bits << static_cast<uint32_t>(bits_per_digit - bit_count)); // the rest of the bits, then zeros
    return text;
}

auto parse_key_text(const std::string_view text) -> std::optional<erhe::net::Shared_key>
{
    if (text.size() > max_invitation_length) {
        return std::nullopt;
    }
    std::array<uint8_t, erhe::net::Shared_key::byte_count> bytes{};
    std::size_t byte_count  = 0;
    uint32_t    bits        = 0;
    int         bit_count   = 0;
    for (const char c : text) {
        if ((c == '-') || (c_space.find(c) != std::string_view::npos)) {
            continue;
        }
        const std::optional<uint32_t> digit = find_digit(c);
        if (!digit.has_value() || (byte_count == bytes.size())) {
            return std::nullopt;
        }
        bits       = (bits << static_cast<uint32_t>(bits_per_digit)) | digit.value();
        bit_count += bits_per_digit;
        if (bit_count >= 8) {
            bit_count -= 8;
            bytes[byte_count] = static_cast<uint8_t>((bits >> static_cast<uint32_t>(bit_count)) & 0xffu);
            ++byte_count;
        }
    }
    const uint32_t rest = bits & ((1u << static_cast<uint32_t>(bit_count)) - 1u);
    if ((byte_count != bytes.size()) || (rest != 0)) {
        return std::nullopt;
    }
    return erhe::net::Shared_key{bytes};
}

auto make_invitation_text(const Invitation& invitation) -> std::string
{
    const bool is_ipv6 = invitation.address.find(':') != std::string::npos;
    return fmt::format(
        "{} {}{}{}:{} {}",
        c_word, is_ipv6 ? "[" : "", invitation.address, is_ipv6 ? "]" : "", invitation.port, make_key_text(invitation.key)
    );
}

auto parse_invitation(const std::string_view text) -> std::optional<Invitation>
{
    if (text.size() > max_invitation_length) {
        return std::nullopt;
    }
    std::string_view rest = trim(text);
    std::string_view word = take_word(rest);
    if (is_program_word(word)) {
        word = take_word(rest);
    }
    const std::optional<Place>                 place = parse_place(word);
    const std::optional<erhe::net::Shared_key> key   = parse_key_text(rest);
    if (!place.has_value() || !place.value().port.has_value() || !key.has_value()) {
        return std::nullopt;
    }
    return Invitation{.address = std::string{place.value().address}, .port = place.value().port.value(), .key = key.value()};
}

auto make_open_invitation_text(const std::string& address, const int port) -> std::string
{
    return fmt::format("{} {}:{}", c_word, address, port);
}

auto parse_open_invitation(const std::string_view text) -> std::optional<Public_address>
{
    if (text.size() > max_invitation_length) {
        return std::nullopt;
    }
    std::string_view rest = trim(text);
    std::string_view word = take_word(rest);
    if (is_program_word(word)) {
        word = take_word(rest);
    }
    const std::optional<Public_address> address = parse_public_address(word);
    return (rest.empty() && address.has_value() && address.value().port.has_value()) ? address : std::nullopt;
}

} // namespace power_deluxe
