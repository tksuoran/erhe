#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace hextiles {

// Reads a JSON file of the user, whose values may all be missing. finish() reports a file that is
// not an object, or has a value of a wrong type, before the program writes it anew.
class Settings_reader
{
public:
    explicit Settings_reader(const std::filesystem::path& path); // there need not be a file

    [[nodiscard]] auto get_bool   (const char* key) -> std::optional<bool>;
    [[nodiscard]] auto get_integer(const char* key) -> std::optional<int64_t>;
    [[nodiscard]] auto get_float  (const char* key) -> std::optional<float>;
    [[nodiscard]] auto get_string (const char* key) -> std::optional<std::string>;
    void add_wrong_value(const char* key); // one that the caller cannot use

    void finish() const;

private:
    template <typename T>
    [[nodiscard]] auto get(const char* key, bool (nlohmann::json::*is_type)() const noexcept) -> std::optional<T>;

    std::filesystem::path m_path;
    nlohmann::json        m_json = nlohmann::json::object();
    std::string           m_problem;
    std::string           m_wrong_keys;
};

} // namespace hextiles
