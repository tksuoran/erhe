#include "erhe_bfxr/js_json.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <system_error>
#include <utility>

namespace erhe::bfxr::js {

namespace {

[[nodiscard]] auto quote(const std::string& text) -> std::string
{
    return nlohmann::ordered_json(text).dump(-1, ' ', false, nlohmann::ordered_json::error_handler_t::replace);
}

void append(std::string& out, const nlohmann::ordered_json& json)
{
    if (json.is_object()) {
        out += '{';
        bool first = true;
        for (const auto& [key, value] : json.items()) {
            if (!first) {
                out += ',';
            }
            first = false;
            out += quote(key);
            out += ':';
            append(out, value);
        }
        out += '}';
    } else if (json.is_array()) {
        out += '[';
        bool first = true;
        for (const nlohmann::ordered_json& value : json) {
            if (!first) {
                out += ',';
            }
            first = false;
            append(out, value);
        }
        out += ']';
    } else if (json.is_number()) {
        const double number = json.get<double>();
        out += is_finite(number) ? number_to_string(number) : std::string{"null"};
    } else if (json.is_string()) {
        out += quote(json.get_ref<const std::string&>());
    } else {
        out += json.dump();
    }
}

constexpr std::string_view c_utf8_bom     = "\xef\xbb\xbf";
constexpr std::string_view c_scalar_chars = "+-.0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";

// The code unit of the escape \uXXXX at i, or -1
[[nodiscard]] auto read_unicode_escape(const std::string_view text, const std::size_t i) -> int
{
    constexpr std::size_t length = 6;
    if ((text.substr(i, 2) != "\\u") || ((text.size() - i) < length)) {
        return -1;
    }
    int                          unit   = 0;
    const char* const            end    = text.data() + i + length;
    const std::from_chars_result result = std::from_chars(text.data() + i + 2, end, unit, 16);
    return ((result.ec == std::errc{}) && (result.ptr == end) && (unit >= 0)) ? unit : -1;
}

// JavaScript texts can hold half of a surrogate pair, UTF-8 cannot: U+FFFD takes its place
[[nodiscard]] auto replace_lone_surrogates(const std::string_view quoted) -> std::string
{
    std::string out;
    out.reserve(quoted.size());
    for (std::size_t i = 0; i < quoted.size(); ) {
        if (quoted[i] != '\\') {
            out += quoted[i++];
            continue;
        }
        const int  unit    = read_unicode_escape(quoted, i);
        const bool is_high = (unit >= 0xd800) && (unit <= 0xdbff);
        const bool is_low  = (unit >= 0xdc00) && (unit <= 0xdfff);
        const int  next    = is_high ? read_unicode_escape(quoted, i + 6) : -1;
        const bool is_pair = (next >= 0xdc00) && (next <= 0xdfff);
        if ((is_high || is_low) && !is_pair) {
            out += "\\ufffd";
            i   += 6;
        } else {
            const std::size_t length = is_pair ? 12 : 2;
            out += quoted.substr(i, length);
            i   += length;
        }
    }
    return out;
}

// Reads the structure within the limits; nlohmann::json reads each text, number and word
class Reader
{
public:
    explicit Reader(const std::string_view text)
        : m_text{text}
    {
    }

    [[nodiscard]] auto read() -> std::optional<nlohmann::ordered_json>
    {
        if (m_text.starts_with(c_utf8_bom)) {
            m_position = c_utf8_bom.size();
        }
        nlohmann::ordered_json json;
        if (!read_value(json, 0)) {
            return {};
        }
        if (peek() != c_end) {
            static_cast<void>(fail_syntax());
            return {};
        }
        return json;
    }

    [[nodiscard]] auto get_error() const -> const std::string& { return m_error; }

private:
    static constexpr int c_end = -1;

    // The next character after white space
    [[nodiscard]] auto peek() -> int
    {
        m_position = std::min(m_text.find_first_not_of(" \t\r\n", m_position), m_text.size());
        return (m_position < m_text.size()) ? static_cast<unsigned char>(m_text[m_position]) : c_end;
    }

    [[nodiscard]] auto take(const char c) -> bool
    {
        if (peek() != c) {
            return false;
        }
        ++m_position;
        return true;
    }

    [[nodiscard]] auto fail_syntax() -> bool
    {
        m_error = (m_position < m_text.size())
            ? fmt::format("JSON syntax error at byte {}", m_position)
            : std::string{"JSON text ends too early"};
        return false;
    }

    // depth counts the arrays and objects around the value
    [[nodiscard]] auto read_value(nlohmann::ordered_json& out, const int depth) -> bool
    {
        const int c = peek();
        if ((c == '{') || (c == '[')) {
            if (depth >= max_nesting) {
                m_error = fmt::format("JSON nested deeper than {} levels", max_nesting);
                return false;
            }
            ++m_position;
            return (c == '{') ? read_object(out, depth) : read_array(out, depth);
        }
        return (c == '"') ? read_string(out) : read_scalar(out);
    }

    [[nodiscard]] auto read_object(nlohmann::ordered_json& out, const int depth) -> bool
    {
        out = nlohmann::ordered_json::object();
        if (take('}')) {
            return true;
        }
        std::size_t key_count = 0;
        do {
            nlohmann::ordered_json key;
            nlohmann::ordered_json value;
            if (peek() != '"') {
                return fail_syntax();
            }
            // Each key is looked up among those before it
            if (++key_count > max_object_keys) {
                m_error = fmt::format("JSON object with more than {} keys", max_object_keys);
                return false;
            }
            if (!read_string(key)) {
                return false;
            }
            if (!take(':')) {
                return fail_syntax();
            }
            if (!read_value(value, depth + 1)) {
                return false;
            }
            out[key.get_ref<const std::string&>()] = std::move(value);
        } while (take(','));
        return take('}') || fail_syntax();
    }

    [[nodiscard]] auto read_array(nlohmann::ordered_json& out, const int depth) -> bool
    {
        out = nlohmann::ordered_json::array();
        if (take(']')) {
            return true;
        }
        do {
            nlohmann::ordered_json value;
            if (!read_value(value, depth + 1)) {
                return false;
            }
            out.push_back(std::move(value));
        } while (take(','));
        return take(']') || fail_syntax();
    }

    [[nodiscard]] auto read_string(nlohmann::ordered_json& out) -> bool
    {
        std::size_t end = m_position + 1;
        while ((end < m_text.size()) && (m_text[end] != '"')) {
            end += (m_text[end] == '\\') ? 2 : 1;
        }
        if (end >= m_text.size()) {
            m_position = m_text.size();
            return fail_syntax();
        }
        const std::string_view quoted = m_text.substr(m_position, end + 1 - m_position);
        return (quoted.find("\\u") != std::string_view::npos)
            ? read_token(out, quoted.size(), replace_lone_surrogates(quoted))
            : read_token(out, quoted.size(), quoted);
    }

    // A number, true, false or null
    [[nodiscard]] auto read_scalar(nlohmann::ordered_json& out) -> bool
    {
        const std::size_t      end   = std::min(m_text.find_first_not_of(c_scalar_chars, m_position), m_text.size());
        const std::string_view token = m_text.substr(m_position, end - m_position);
        return read_token(out, token.size(), token);
    }

    // length is that of the token in the text
    [[nodiscard]] auto read_token(nlohmann::ordered_json& out, const std::size_t length, const std::string_view token) -> bool
    {
        try {
            out = nlohmann::ordered_json::parse(token);
        } catch (const nlohmann::ordered_json::out_of_range&) {
            // A number beyond double, such as 1e999, is infinite in JavaScript
            constexpr double infinity = std::numeric_limits<double>::infinity();
            out = token.starts_with('-') ? -infinity : infinity;
        } catch (const nlohmann::ordered_json::parse_error&) {
            return fail_syntax();
        }
        m_position += length;
        return true;
    }

    std::string_view m_text;
    std::size_t      m_position{0};
    std::string      m_error;
};

} // anonymous namespace

auto number_to_string(const double x) -> std::string
{
    if (is_nan(x)) {
        return "NaN";
    }
    if (!is_finite(x)) {
        return (x < 0.0) ? "-Infinity" : "Infinity";
    }
    if (x == 0.0) {
        return "0";
    }

    // fmt gives the shortest digits that read back to x, as "0.00125" or "1.25e-07"
    const std::string text     = fmt::format("{}", js::abs(x));
    const std::size_t e        = text.find('e');
    std::string       digits   = text.substr(0, e);
    int               exponent = 0;
    if (e != std::string::npos) {
        const char* const begin = text.data() + e + ((text[e + 1] == '+') ? 2 : 1);
        std::from_chars(begin, text.data() + text.size(), exponent);
    }
    const std::size_t dot   = digits.find('.');
    int               point = exponent + static_cast<int>((dot == std::string::npos) ? digits.size() : dot); // digits before the decimal point
    if (dot != std::string::npos) {
        digits.erase(dot, 1);
    }
    while (digits.front() == '0') {
        digits.erase(0, 1);
        --point;
    }
    while (digits.back() == '0') {
        digits.pop_back();
    }
    exponent = point - 1;

    const int         digit_count = static_cast<int>(digits.size());
    const std::string sign        = (x < 0.0) ? "-" : "";
    if ((point > 21) || (point <= -6)) {
        const std::string fraction = (digit_count > 1) ? ("." + digits.substr(1)) : std::string{};
        return fmt::format("{}{}{}e{}{}", sign, digits.front(), fraction, (exponent < 0) ? '-' : '+', (exponent < 0) ? -exponent : exponent);
    }
    if (point <= 0) {
        return sign + "0." + std::string(static_cast<std::size_t>(-point), '0') + digits;
    }
    if (digit_count <= point) {
        return sign + digits + std::string(static_cast<std::size_t>(point - digit_count), '0');
    }
    return sign + digits.substr(0, static_cast<std::size_t>(point)) + "." + digits.substr(static_cast<std::size_t>(point));
}

auto to_fixed(const double x, const int digits) -> std::string
{
    if (!is_finite(x) || (js::abs(x) >= 1e21)) {
        return number_to_string(x);
    }
    double magnitude = js::abs(x);
    // fmt rounds the exact value and gives a tie to the even digit, JavaScript to the larger number
    const double scaled = std::ldexp(magnitude, digits + 1);
    const bool   is_tie = js::mod(scaled, 2.0) == 1.0;
    if (is_tie) {
        magnitude = std::nextafter(magnitude, std::numeric_limits<double>::infinity());
    }
    return fmt::format("{}{:.{}f}", (x < 0.0) ? "-" : "", magnitude, digits);
}

auto parse(const std::string_view text, std::string& out_error) -> std::optional<nlohmann::ordered_json>
{
    Reader reader{text};
    std::optional<nlohmann::ordered_json> json = reader.read();
    if (!json.has_value()) {
        out_error = reader.get_error();
    }
    return json;
}

auto is_truthy(const nlohmann::ordered_json& json) -> bool
{
    if (json.is_number()) {
        return json.get<double>() != 0.0;
    }
    if (json.is_string()) {
        return !json.get_ref<const std::string&>().empty();
    }
    return !json.is_null() && (json != false);
}

auto stringify(const nlohmann::ordered_json& json) -> std::string
{
    std::string out;
    append(out, json);
    return out;
}

auto stringify(const Params& params) -> std::string
{
    return stringify(params_to_json(params));
}

auto slice(const std::string_view text, const std::size_t max_length) -> std::string
{
    std::size_t units = 0;
    for (std::size_t i = 0; i < text.size(); ) {
        const unsigned char lead  = static_cast<unsigned char>(text[i]);
        const std::size_t   bytes = (lead >= 0xf0) ? 4 : (lead >= 0xe0) ? 3 : (lead >= 0xc0) ? 2 : 1;
        units += (bytes == 4) ? 2 : 1;
        if (units > max_length) {
            return std::string{text.substr(0, i)};
        }
        i += bytes;
    }
    return std::string{text};
}

} // namespace erhe::bfxr::js

namespace erhe::bfxr {

auto value_to_json(const Parameter_value& value) -> nlohmann::ordered_json
{
    if (const double* const number = value.find_number(); number != nullptr) {
        return *number;
    }
    if (const std::string* const text = value.find_text(); text != nullptr) {
        return *text;
    }
    if (const Transition* const transition = value.find_transition(); transition != nullptr) {
        nlohmann::ordered_json json = nlohmann::ordered_json::object();
        json["start"] = transition->start;
        json["end"]   = transition->end;
        json["curve"] = transition->curve;
        return json;
    }
    return nlohmann::ordered_json::parse(value.find_other()->json);
}

auto value_from_json(const nlohmann::ordered_json& json) -> Parameter_value
{
    if (json.is_number()) {
        return json.get<double>();
    }
    if (json.is_string()) {
        return json.get<std::string>();
    }
    if (json.is_object() && (json.contains("start") || json.contains("end") || json.contains("curve"))) {
        const auto number = [&json](const char* const key) -> double {
            const auto i = json.find(key);
            return ((i != json.end()) && i->is_number()) ? i->get<double>() : js::nan;
        };
        const auto curve = json.find("curve");
        return Transition{
            .start = number("start"),
            .end   = number("end"),
            .curve = ((curve != json.end()) && curve->is_string()) ? curve->get<std::string>() : std::string{}
        };
    }
    return Other_value{.json = js::stringify(json)};
}

auto params_to_json(const Params& params) -> nlohmann::ordered_json
{
    nlohmann::ordered_json json = nlohmann::ordered_json::object();
    for (const Params::Entry& entry : params) {
        json[entry.name] = value_to_json(entry.value);
    }
    return json;
}

auto params_from_json(const nlohmann::ordered_json& json) -> Params
{
    Params params;
    if (json.is_object()) {
        for (const auto& [key, value] : json.items()) {
            params.set(key, value_from_json(value));
        }
    }
    return params;
}

} // namespace erhe::bfxr
