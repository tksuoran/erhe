#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace power_deluxe {

// What a store does at the start with a file that it reported as damaged
enum class Settings_repair : unsigned int {
    none = 0,   // an automated run
    write_anew, // once, so that the next start does not report it again
    never_write // a newer version of the program wrote it: the store does not write it in this run
};

// Every store writes it as "version"; a file without one is of version 1. Goes up when an older program could not
// take what a store writes, or would lose it.
inline constexpr int settings_file_version = 1;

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

    [[nodiscard]] auto finish() const -> Settings_repair; // write_anew: the file is damaged, and a copy keeps its content; never_write: it is of a newer version

private:
    template <typename T>
    [[nodiscard]] auto get(const char* key, bool (nlohmann::json::*is_type)() const noexcept) -> std::optional<T>;

    std::filesystem::path m_path;
    nlohmann::json        m_json = nlohmann::json::object();
    std::string           m_problem;
    std::string           m_wrong_keys;
    bool                  m_is_newer{false};
};

} // namespace power_deluxe
