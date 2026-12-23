#include "erhe_bfxr/js_json.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <charconv>
#include <cmath>
#include <limits>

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
    bool       is_too_deep = false;
    using Event = nlohmann::ordered_json::parse_event_t;
    // depth counts the arrays and objects around the one that starts
    const auto check_depth = [&is_too_deep](const int depth, const Event event, nlohmann::ordered_json&) -> bool {
        const bool is_start = (event == Event::object_start) || (event == Event::array_start);
        is_too_deep = is_too_deep || (is_start && (depth >= max_nesting));
        return !is_too_deep;
    };
    try {
        nlohmann::ordered_json json = nlohmann::ordered_json::parse(text, check_depth);
        if (!is_too_deep) {
            return json;
        }
        out_error = fmt::format("JSON nested deeper than {} levels", max_nesting);
    } catch (const nlohmann::ordered_json::exception& e) {
        out_error = e.what();
    }
    return {};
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
