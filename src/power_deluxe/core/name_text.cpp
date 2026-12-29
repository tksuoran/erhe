#include "name_text.hpp"

#include "types.hpp"

#include <algorithm>
#include <cstddef>

namespace power_deluxe {

auto is_utf8(const std::string_view text) -> bool
{
    const auto is_byte_within = [text](const std::size_t index, const unsigned int min, const unsigned int max) -> bool {
        const unsigned int byte = (index < text.size()) ? static_cast<unsigned char>(text[index]) : 0u;
        return (byte >= min) && (byte <= max);
    };
    for (std::size_t i = 0; i < text.size();) {
        const unsigned int lead = static_cast<unsigned char>(text[i]);
        std::size_t        length{1};
        unsigned int       second_min{0x80u};
        unsigned int       second_max{0xbfu};
        if (lead >= 0x80u) {
            if ((lead < 0xc2u) || (lead > 0xf4u)) {
                return false;
            }
            length = (lead < 0xe0u) ? 2 : ((lead < 0xf0u) ? 3 : 4);
            switch (lead) {
                case 0xe0u: second_min = 0xa0u; break; // overlong below
                case 0xedu: second_max = 0x9fu; break; // surrogates above
                case 0xf0u: second_min = 0x90u; break; // overlong below
                case 0xf4u: second_max = 0x8fu; break; // above U+10FFFF
                default:                        break;
            }
            if (!is_byte_within(i + 1, second_min, second_max)) {
                return false;
            }
            for (std::size_t k = 2; k < length; ++k) {
                if (!is_byte_within(i + k, 0x80u, 0xbfu)) {
                    return false;
                }
            }
        }
        i += length;
    }
    return true;
}

auto has_control_character(const std::string_view text) -> bool
{
    return std::any_of(text.begin(), text.end(), [](const char c) -> bool { return (static_cast<unsigned char>(c) < 0x20u) || (c == 0x7f); });
}

auto count_characters(const std::string_view text) -> std::size_t
{
    return static_cast<std::size_t>(
        std::count_if(text.begin(), text.end(), [](const char c) -> bool { return (static_cast<unsigned char>(c) & 0xc0u) != 0x80u; })
    );
}

auto is_valid_player_message(const std::string_view text) -> bool
{
    return
        (text.find_first_not_of(' ') != std::string_view::npos) &&
        !has_control_character(text) &&
        is_utf8(text) &&
        (count_characters(text) <= static_cast<std::size_t>(max_message_characters));
}

auto is_valid_city_name(const std::string_view name) -> bool
{
    return (name.size() <= static_cast<std::size_t>(max_name_length)) && !has_control_character(name) && is_utf8(name);
}

} // namespace power_deluxe
