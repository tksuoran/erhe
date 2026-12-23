#pragma once

#include "erhe_bfxr/js_math.hpp"

#include <concepts>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace erhe::bfxr {

// Value of a KNOB_TRANSITION. NaN and an empty curve stand for a missing field.
class Transition
{
public:
    double      start{js::nan};
    double      end  {js::nan};
    std::string curve;

    [[nodiscard]] auto operator==(const Transition&) const -> bool = default;
};

// A JSON value from a file that is no number, text or transition; kept to be written back
class Other_value
{
public:
    std::string json;

    [[nodiscard]] auto operator==(const Other_value&) const -> bool = default;
};

class Parameter_value
{
public:
    template <typename T> requires (std::integral<T> || std::floating_point<T>) && (!std::same_as<T, bool>)
    Parameter_value(const T value) : m_value{static_cast<double>(value)} {}

    Parameter_value(const char*      value) : m_value{std::string{value}} {}
    Parameter_value(std::string_view value) : m_value{std::string{value}} {}
    Parameter_value(std::string      value) : m_value{std::move(value)} {}
    Parameter_value(Transition       value) : m_value{std::move(value)} {}
    Parameter_value(Other_value      value) : m_value{std::move(value)} {}
    Parameter_value(bool) = delete;

    // NaN when it is no number, as undefined in JavaScript arithmetic
    [[nodiscard]] auto as_number      () const -> double;
    [[nodiscard]] auto find_number    () const -> const double*;
    [[nodiscard]] auto find_text      () const -> const std::string*;
    [[nodiscard]] auto find_transition() const -> const Transition*;
    [[nodiscard]] auto find_other     () const -> const Other_value*;

    [[nodiscard]] auto operator==(const Parameter_value&) const -> bool = default;

private:
    std::variant<double, std::string, Transition, Other_value> m_value;
};

// A JavaScript object used as a dictionary: iterates in insertion order
template <typename T>
class Ordered_map
{
public:
    class Entry
    {
    public:
        std::string name;
        T           value;

        [[nodiscard]] auto operator==(const Entry&) const -> bool = default;
    };

    [[nodiscard]] auto find(const std::string_view name) const -> const T*
    {
        for (const Entry& entry : m_entries) {
            if (entry.name == name) {
                return &entry.value;
            }
        }
        return nullptr;
    }

    [[nodiscard]] auto contains(const std::string_view name) const -> bool { return find(name) != nullptr; }

    // A new name goes to the end, a known one keeps its place
    void set(const std::string_view name, T value)
    {
        for (Entry& entry : m_entries) {
            if (entry.name == name) {
                entry.value = std::move(value);
                return;
            }
        }
        m_entries.push_back(Entry{.name = std::string{name}, .value = std::move(value)});
    }

    [[nodiscard]] auto begin() const { return m_entries.begin(); }
    [[nodiscard]] auto end  () const { return m_entries.end(); }
    [[nodiscard]] auto size () const -> std::size_t { return m_entries.size(); }
    [[nodiscard]] auto empty() const -> bool { return m_entries.empty(); }

    [[nodiscard]] auto operator==(const Ordered_map& other) const -> bool { return m_entries == other.m_entries; }

private:
    std::vector<Entry> m_entries;
};

class Params : public Ordered_map<Parameter_value>
{
public:
    // NaN when it is missing or no number
    [[nodiscard]] auto get_number     (std::string_view name) const -> double;
    // Empty when it is missing or no text
    [[nodiscard]] auto get_text       (std::string_view name) const -> std::string_view;
    [[nodiscard]] auto find_transition(std::string_view name) const -> const Transition*;
};

using Locked_params = Ordered_map<bool>;

} // namespace erhe::bfxr
