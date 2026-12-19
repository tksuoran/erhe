#include "view_settings_store.hpp"

#include "session_log.hpp"

#include "erhe_file/file.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <system_error>

namespace hextiles {

namespace {

void read_display(const nlohmann::json& json, const char* const key, Mark_display& out_display)
{
    if (json.contains(key) && json[key].is_boolean()) {
        out_display = json[key].get<bool>() ? Mark_display::on : Mark_display::off;
    }
}

}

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
    if (json.contains("sound") && json["sound"].is_boolean()) {
        m_settings.sound = json["sound"].get<bool>() ? Sound_mode::on : Sound_mode::off;
    }
    if (json.contains("volume") && json["volume"].is_number_integer()) {
        m_settings.volume = static_cast<int>(std::clamp<int64_t>(json["volume"].get<int64_t>(), 0, 100));
    }
    read_display(json, "move_point_marks", m_settings.move_marks);
    read_display(json, "health_bars",      m_settings.health_bars);
    read_display(json, "fuel_range",       m_settings.fuel_range);
    read_display(json, "city_production",  m_settings.production);
    read_display(json, "city_names",       m_settings.city_names);
    read_display(json, "svg_icons",        m_settings.svg_icons);
    m_saved_settings = m_settings;
}

void View_settings_store::set(const View_settings& settings)
{
    m_settings = settings;
}

void View_settings_store::save()
{
    if (m_settings == m_saved_settings) {
        return;
    }
    m_saved_settings = m_settings;
    const nlohmann::json json{
        {"animation", m_settings.animation == Animation_mode::on},
        {"selection", (m_settings.selection == Selection_style::blink) ? "blink" : "pulse"},
        {"sound",     m_settings.sound == Sound_mode::on},
        {"volume",    m_settings.volume},
        {"move_point_marks", m_settings.move_marks  == Mark_display::on},
        {"health_bars",      m_settings.health_bars == Mark_display::on},
        {"fuel_range",       m_settings.fuel_range  == Mark_display::on},
        {"city_production",  m_settings.production  == Mark_display::on},
        {"city_names",       m_settings.city_names  == Mark_display::on},
        {"svg_icons",        m_settings.svg_icons   == Mark_display::on}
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
