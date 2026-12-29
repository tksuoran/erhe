#include "settings_reader.hpp"

#include "erhe_file/damaged_file.hpp"
#include "erhe_file/file.hpp"

#include <system_error>
#include <utility>

namespace power_deluxe {

Settings_reader::Settings_reader(const std::filesystem::path& path)
    : m_path{path}
{
    std::error_code error;
    if (!std::filesystem::exists(m_path, error)) {
        return;
    }
    const std::optional<std::string> text = erhe::file::read("settings", m_path);
    nlohmann::json                   json = nlohmann::json::parse(text.value_or(""), nullptr, false);
    if (json.is_object()) {
        m_json     = std::move(json);
        m_is_newer = get_integer("version").value_or(1) > settings_file_version;
    } else {
        m_problem = "it is not a JSON object, the defaults are used";
    }
}

template <typename T>
auto Settings_reader::get(const char* const key, bool (nlohmann::json::*const is_type)() const noexcept) -> std::optional<T>
{
    const nlohmann::json::const_iterator i = m_json.find(key);
    if (i == m_json.end()) {
        return std::nullopt;
    }
    if (!((*i).*is_type)()) {
        add_wrong_value(key);
        return std::nullopt;
    }
    return i->template get<T>();
}

auto Settings_reader::get_bool   (const char* const key) -> std::optional<bool>        { return get<bool>       (key, &nlohmann::json::is_boolean); }
auto Settings_reader::get_integer(const char* const key) -> std::optional<int64_t>     { return get<int64_t>    (key, &nlohmann::json::is_number_integer); }
auto Settings_reader::get_float  (const char* const key) -> std::optional<float>       { return get<float>      (key, &nlohmann::json::is_number); }
auto Settings_reader::get_string (const char* const key) -> std::optional<std::string> { return get<std::string>(key, &nlohmann::json::is_string); }

void Settings_reader::add_wrong_value(const char* const key)
{
    m_wrong_keys += m_wrong_keys.empty() ? key : (std::string{", "} + key);
}

auto Settings_reader::finish() const -> Settings_repair
{
    if (m_is_newer) {
        erhe::file::report_newer_file(m_path);
        return Settings_repair::never_write;
    }
    if (m_problem.empty() && m_wrong_keys.empty()) {
        return Settings_repair::none;
    }
    const std::string problem = m_problem.empty() ? ("values that cannot be used have their defaults: " + m_wrong_keys) : m_problem;
    const bool        is_kept = erhe::file::report_damaged_file(m_path, problem, erhe::file::Damaged_file_copy::make);
    return is_kept ? Settings_repair::write_anew : Settings_repair::none;
}

} // namespace power_deluxe
