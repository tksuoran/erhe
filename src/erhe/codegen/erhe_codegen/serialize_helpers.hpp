#pragma once

#include "erhe_codegen/deserialize_problems.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <simdjson.h>

namespace erhe::codegen {

// Serialization helpers (append to output string) -- implemented in .cpp
void serialize_string(std::string& out, std::string_view value);
void serialize_bool  (std::string& out, bool value);
void serialize_int   (std::string& out, int64_t value);
void serialize_uint  (std::string& out, uint64_t value);
void serialize_float (std::string& out, float value);
void serialize_double(std::string& out, double value);

// Per-element serialization (used by array/vector templates)
inline void serialize_element(std::string& out, bool value)               { serialize_bool(out, value); }
inline void serialize_element(std::string& out, int8_t value)             { serialize_int(out, value); }
inline void serialize_element(std::string& out, uint8_t value)            { serialize_uint(out, value); }
inline void serialize_element(std::string& out, int16_t value)            { serialize_int(out, value); }
inline void serialize_element(std::string& out, uint16_t value)           { serialize_uint(out, value); }
inline void serialize_element(std::string& out, int32_t value)            { serialize_int(out, value); }
inline void serialize_element(std::string& out, uint32_t value)           { serialize_uint(out, value); }
// Only provide int/unsigned int overloads if they are distinct types from int32_t/uint32_t
template <typename T, std::enable_if_t<std::is_same_v<T, int> && !std::is_same_v<int, int32_t>, int> = 0>
inline void serialize_element(std::string& out, T value)                  { serialize_int(out, value); }
template <typename T, std::enable_if_t<std::is_same_v<T, unsigned int> && !std::is_same_v<unsigned int, uint32_t>, int> = 0>
inline void serialize_element(std::string& out, T value)                  { serialize_uint(out, value); }
inline void serialize_element(std::string& out, int64_t value)            { serialize_int(out, value); }
inline void serialize_element(std::string& out, uint64_t value)           { serialize_uint(out, value); }
inline void serialize_element(std::string& out, float value)              { serialize_float(out, value); }
inline void serialize_element(std::string& out, double value)             { serialize_double(out, value); }
inline void serialize_element(std::string& out, const std::string& value) { serialize_string(out, value); }

// Post-process a fully built object string ("{\n ... \n<indent>}") produced by a
// generated serialize(): collapse it onto one line when it has exactly one member and
// that member is a single-line, non-object value. An omit-defaults struct that reduced to
// just its version key then prints as "{ \"_version\": 2 }" instead of three lines, so
// arrays of such structs read one element per line.
//
// Detection is by newline count: a lone scalar / inline member yields exactly two newlines
// (one after '{', one before '}'); a second member, or a multi-line value (nested object,
// array of objects), adds more and is left untouched. A single member whose value is
// itself an object ('{') is also left multi-line, per "single non-struct member".
inline void collapse_single_line_object(std::string& out)
{
    if (std::count(out.begin(), out.end(), '\n') != 2) {
        return;
    }
    const std::size_t first_newline = out.find('\n');
    const std::size_t last_newline  = out.rfind('\n');
    std::size_t member_begin = first_newline + 1;
    while ((member_begin < last_newline) && (out[member_begin] == ' ')) {
        ++member_begin;
    }
    const std::string member = out.substr(member_begin, last_newline - member_begin);
    const std::size_t separator = member.find("\": ");
    if ((separator != std::string::npos) && ((separator + 3) < member.size()) && (member[separator + 3] == '{')) {
        return;
    }
    out = "{ " + member + " }";
}

// Deserialization helpers -- inline to avoid simdjson ABI mismatch
// (simdjson::ondemand::value resolves to a platform-specific namespace like
// simdjson::haswell::ondemand::value, which can differ between translation
// units compiled with different /arch flags), but never inlined into the
// generated deserialize() (doc/erhe/codegen.md "Generated deserialize code size").
#if defined(_MSC_VER) && !defined(__clang__)
#   define ERHE_CODEGEN_NOINLINE __declspec(noinline)
#else
#   define ERHE_CODEGEN_NOINLINE __attribute__((noinline))
#endif

ERHE_CODEGEN_NOINLINE inline auto find_field(simdjson::ondemand::object& obj, std::string_view key, simdjson::ondemand::value& out) -> bool
{
    const bool is_found = (obj[key].get(out) == simdjson::SUCCESS);
    if (is_found) {
        Deserialize_problems::set_current_key(key);
    }
    return is_found;
}

// A value that the field cannot take, which keeps its default. null is how a float that is not finite is written.
ERHE_CODEGEN_NOINLINE inline void report_wrong_value(simdjson::ondemand::value val)
{
    simdjson::ondemand::json_type type;
    if (val.type().get(type) || (type != simdjson::ondemand::json_type::null)) {
        Deserialize_problems::add_wrong_value();
    }
}

ERHE_CODEGEN_NOINLINE inline void deserialize_field(simdjson::ondemand::value val, bool& out)
{
    bool v;
    if (!val.get_bool().get(v)) {
        out = v;
    } else {
        report_wrong_value(val);
    }
}

// An integer that does not fit the field is a wrong value
template <typename T>
    requires (std::is_integral_v<T> && !std::is_same_v<T, bool>)
ERHE_CODEGEN_NOINLINE inline void deserialize_field(simdjson::ondemand::value val, T& out)
{
    if constexpr (std::is_signed_v<T>) {
        int64_t v;
        if (!val.get_int64().get(v) && std::in_range<T>(v)) {
            out = static_cast<T>(v);
            return;
        }
    } else {
        uint64_t v;
        if (!val.get_uint64().get(v) && std::in_range<T>(v)) {
            out = static_cast<T>(v);
            return;
        }
    }
    report_wrong_value(val);
}
ERHE_CODEGEN_NOINLINE inline void deserialize_field(simdjson::ondemand::value val, float& out)
{
    double v; // one beyond the range of float would become infinity
    if (!val.get_double().get(v) && (std::abs(v) <= static_cast<double>(std::numeric_limits<float>::max()))) {
        out = static_cast<float>(v);
    } else {
        report_wrong_value(val);
    }
}
ERHE_CODEGEN_NOINLINE inline void deserialize_field(simdjson::ondemand::value val, double& out)
{
    double v;
    if (!val.get_double().get(v)) {
        out = v;
    } else {
        report_wrong_value(val);
    }
}
ERHE_CODEGEN_NOINLINE inline void deserialize_field(simdjson::ondemand::value val, std::string& out)
{
    std::string_view v;
    if (!val.get_string().get(v)) {
        out = v;
    } else {
        report_wrong_value(val);
    }
}

// Deserialization helpers (glm) -- inline for same reason
template <glm::length_t N, typename T, glm::qualifier Q>
ERHE_CODEGEN_NOINLINE inline void deserialize_field(simdjson::ondemand::value val, glm::vec<N, T, Q>& out)
{
    simdjson::ondemand::array arr;
    if (val.get_array().get(arr)) {
        report_wrong_value(val);
        return;
    }
    glm::length_t i = 0;
    for (auto element : arr) {
        if (i >= N) break;
        simdjson::ondemand::value elem_val;
        if (!element.get(elem_val)) {
            deserialize_field(elem_val, out[i]);
        }
        ++i;
    }
}
ERHE_CODEGEN_NOINLINE inline void deserialize_field(simdjson::ondemand::value val, glm::mat4& out)
{
    simdjson::ondemand::array arr;
    if (val.get_array().get(arr)) {
        report_wrong_value(val);
        return;
    }
    glm::length_t i = 0;
    for (auto element : arr) {
        if (i >= 16) break;
        simdjson::ondemand::value elem_val;
        if (!element.get(elem_val)) {
            deserialize_field(elem_val, out[i / 4][i % 4]);
        }
        ++i;
    }
}

// Serialization helpers (glm) -- implemented in .cpp
void serialize_vec2 (std::string& out, const glm::vec2&  value);
void serialize_vec3 (std::string& out, const glm::vec3&  value);
void serialize_vec4 (std::string& out, const glm::vec4&  value);
void serialize_ivec2(std::string& out, const glm::ivec2& value);
void serialize_ivec3(std::string& out, const glm::ivec3& value);
void serialize_mat4 (std::string& out, const glm::mat4&  value);

// Serialization helpers (vector/array) -- templates in header
template <typename T, std::size_t N>
void serialize_array(std::string& out, const std::array<T, N>& value)
{
    out += '[';
    for (std::size_t i = 0; i < N; ++i) {
        if (i > 0) out += ',';
        serialize_element(out, value[i]);
    }
    out += ']';
}

template <typename T>
void serialize_vector(std::string& out, const std::vector<T>& value)
{
    out += '[';
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (i > 0) out += ',';
        serialize_element(out, value[i]);
    }
    out += ']';
}

// Deserialization helpers (vector/array) -- templates in header
template <typename T, std::size_t N>
ERHE_CODEGEN_NOINLINE void deserialize_field(simdjson::ondemand::value val, std::array<T, N>& out)
{
    simdjson::ondemand::array arr;
    if (!val.get_array().get(arr)) {
        std::size_t i = 0;
        for (auto element : arr) {
            if (i >= N) break;
            simdjson::ondemand::value elem_val;
            if (!element.get(elem_val)) {
                deserialize_field(elem_val, out[i]);
            }
            ++i;
        }
    } else {
        report_wrong_value(val);
    }
}

template <typename T>
ERHE_CODEGEN_NOINLINE void deserialize_field(simdjson::ondemand::value val, std::vector<T>& out)
{
    simdjson::ondemand::array arr;
    if (!val.get_array().get(arr)) {
        out.clear();
        for (auto element : arr) {
            T item{};
            simdjson::ondemand::value elem_val;
            if (!element.get(elem_val)) {
                deserialize_field(elem_val, item);
            }
            out.push_back(std::move(item));
        }
    } else {
        report_wrong_value(val);
    }
}

} // namespace erhe::codegen
