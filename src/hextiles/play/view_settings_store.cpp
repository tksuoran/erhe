#include "view_settings_store.hpp"

#include "session_log.hpp"

#include "erhe_file/file.hpp"

#include <nlohmann/json.hpp>

#include <optional>
#include <string>
#include <system_error>

namespace hextiles {

View_settings_store::View_settings_store(const std::filesystem::path& path)
    : m_path{path}
{
    std::error_code error;
    if (!std::filesystem::exists(m_path, error)) {
        return;
    }
    const std::optional<std::string> text = erhe::file::read("view settings", m_path);
    const nlohmann::json             json = nlohmann::json::parse(text.value_or(""), nullptr, false);
    if (!json.is_object()) {
        return;
    }
    if (json.contains("animation") && json["animation"].is_boolean()) {
        m_settings.animation = json["animation"].get<bool>() ? Animation_mode::on : Animation_mode::off;
    }
    if (json.contains("selection") && json["selection"].is_string()) {
        m_settings.selection = (json["selection"].get_ref<const std::string&>() == "blink") ? Selection_style::blink : Selection_style::pulse;
    }
}

void View_settings_store::set(const View_settings& settings)
{
    if (settings == m_settings) {
        return;
    }
    m_settings = settings;
    const nlohmann::json json{
        {"animation", m_settings.animation == Animation_mode::on},
        {"selection", (m_settings.selection == Selection_style::blink) ? "blink" : "pulse"}
    };
    std::error_code error;
    std::filesystem::create_directories(m_path.parent_path(), error);
    if (error || !erhe::file::write_file_via_temp(m_path, json.dump(1))) {
        log_session->warn("The settings of the map could not be stored for the next time");
    }
}

auto View_settings_store::get() const -> const View_settings&
{
    return m_settings;
}

} // namespace hextiles
