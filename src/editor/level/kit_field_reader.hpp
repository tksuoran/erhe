#pragma once

#include "level/kit_enum_name.hpp"
#include "graph_editor/json_number.hpp"

#include <fmt/format.h>
#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace editor {

// Reads the fields of a graph node that a kit shape is made of: the keys an object has; the first that does not fit, and
// one that nothing read, gives the refusal.
class Kit_field_reader
{
public:
    explicit Kit_field_reader(const nlohmann::json& in)
        : m_in{in}
    {
    }

    void read_text(const char* const key, std::string& out)
    {
        if (const nlohmann::json* const value = find(key); value != nullptr) {
            if (value->is_string()) {
                out = value->get<std::string>();
            } else {
                refuse(key, "a string");
            }
        }
    }

    void read_texts(const char* const key, std::vector<std::string>& out)
    {
        read_list(key, "a list of strings", out, [](const nlohmann::json& entry, std::string& text) {
            if (!entry.is_string()) {
                return false;
            }
            text = entry.get<std::string>();
            return true;
        });
    }

    void read_bool(const char* const key, bool& out)
    {
        if (const nlohmann::json* const value = find(key); value != nullptr) {
            if (value->is_boolean()) {
                out = value->get<bool>();
            } else {
                refuse(key, "true or false");
            }
        }
    }

    void read_float(const char* const key, float& out)
    {
        if (const nlohmann::json* const value = find(key); value != nullptr) {
            if (is_finite_number(*value)) {
                out = value->get<float>();
            } else {
                refuse(key, "a number");
            }
        }
    }

    void read_vec3(const char* const key, glm::vec3& out)
    {
        if (const nlohmann::json* const value = find(key); value != nullptr) {
            glm::vec3 v{0.0f};
            bool      is_read = value->is_array() && (value->size() == 3);
            for (int i = 0; is_read && (i < 3); ++i) {
                const nlohmann::json& component = (*value)[static_cast<std::size_t>(i)];
                is_read = is_finite_number(component);
                v[i]    = is_read ? component.get<float>() : 0.0f;
            }
            if (is_read) {
                out = v;
            } else {
                refuse(key, "three numbers");
            }
        }
    }

    void read_int(const char* const key, int& out)
    {
        if (const nlohmann::json* const value = find(key); value != nullptr) {
            if (value->is_number_integer() && is_json_number<int>(*value)) {
                out = value->get<int>();
            } else {
                refuse(key, "a whole number");
            }
        }
    }

    template <typename T>
    void read_name(const char* const key, const T last, T& out)
    {
        if (const nlohmann::json* const value = find(key); value != nullptr) {
            if (!read_name_value(*value, last, out)) {
                refuse(key, get_names(last));
            }
        }
    }

    template <typename T>
    void read_names(const char* const key, const T last, std::vector<T>& out)
    {
        read_list(key, "a list of " + get_names(last), out, [last](const nlohmann::json& entry, T& value) { return read_name_value(entry, last, value); });
    }

    template <typename T, typename Read>
    void read_list(const char* const key, const std::string& wanted, std::vector<T>& out, const Read& read)
    {
        const nlohmann::json* const value = find(key);
        if (value == nullptr) {
            return;
        }
        std::vector<T> list;
        bool           is_read = value->is_array();
        for (std::size_t i = 0, end = is_read ? value->size() : 0; is_read && (i < end); ++i) {
            is_read = read((*value)[i], list.emplace_back());
        }
        if (is_read) {
            out = std::move(list);
        } else {
            refuse(key, wanted);
        }
    }

    void read_vec2(const char* const key, glm::vec2& out)
    {
        std::vector<float> values;
        read_list(key, "two numbers", values, [](const nlohmann::json& entry, float& value) {
            const bool is_read = is_finite_number(entry);
            value = is_read ? entry.get<float>() : 0.0f;
            return is_read;
        });
        if (values.size() == 2) {
            out = glm::vec2{values[0], values[1]};
        } else if (find(key) != nullptr) {
            refuse(key, "two numbers");
        }
    }

    void read_int_in(const char* const key, const int min_value, const int max_value, int& out)
    {
        int value = out;
        read_int(key, value);
        if (find(key) == nullptr) {
            return;
        }
        if ((value < min_value) || (value > max_value)) {
            refuse(key, fmt::format("from {} to {}", min_value, max_value));
        } else {
            out = value;
        }
    }

    // Null when the object lacks the key or the reader has refused.
    [[nodiscard]] auto find(const char* const key) -> const nlohmann::json*
    {
        if (std::ranges::find(m_keys, std::string_view{key}) == m_keys.end()) {
            m_keys.push_back(key);
        }
        const nlohmann::json::const_iterator i = m_in.find(key);
        return (m_refusal.empty() && (i != m_in.end())) ? &*i : nullptr;
    }

    void refuse(const char* const key, const std::string& wanted)
    {
        m_refusal = fmt::format("'{}' must be {}, not {}", key, wanted, m_in[key].dump());
    }

    // Once every field was read.
    [[nodiscard]] auto finish() -> const std::string&
    {
        for (nlohmann::json::const_iterator i = m_in.begin(); m_refusal.empty() && (i != m_in.end()); ++i) {
            if (std::ranges::find(m_keys, std::string_view{i.key()}) == m_keys.end()) {
                m_refusal = fmt::format("there is no field '{}'", i.key());
            }
        }
        return m_refusal;
    }

private:
    // The fields of a live node may hold a NaN or an infinity, which no field of a shape means.
    [[nodiscard]] static auto is_finite_number(const nlohmann::json& value) -> bool
    {
        return is_json_number<float>(value) && std::isfinite(value.get<float>());
    }

    template <typename T>
    [[nodiscard]] static auto read_name_value(const nlohmann::json& value, const T last, T& out) -> bool
    {
        const std::optional<T> parsed = value.is_string() ? parse_kit_enum_name<T>(value.get_ref<const std::string&>(), last) : std::nullopt;
        if (parsed.has_value()) {
            out = parsed.value();
        }
        return parsed.has_value();
    }

    template <typename T>
    [[nodiscard]] static auto get_names(const T last) -> std::string
    {
        std::string names = "one of";
        for (unsigned int i = 0; i <= static_cast<unsigned int>(last); ++i) {
            names += (i == 0) ? " " : ", ";
            names += c_str(static_cast<T>(i));
        }
        return names;
    }

    const nlohmann::json&         m_in;
    std::vector<std::string_view> m_keys; // asked for; they are literals
    std::string                   m_refusal;
};

} // namespace editor
