#include "view_settings_store.hpp"

#include "session_log.hpp"

#include "erhe_file/damaged_file.hpp"
#include "erhe_file/file.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <system_error>

namespace power_deluxe {

namespace {

template <typename T>
void read_choice(Settings_reader& reader, const char* const key, const T on, const T off, T& out_choice)
{
    const std::optional<bool> is_on = reader.get_bool(key);
    if (is_on.has_value()) {
        out_choice = is_on.value() ? on : off;
    }
}

}

auto c_str(const Recap_speed speed) -> const char*
{
    switch (speed) {
        case Recap_speed::quarter:    return "1/4 speed";
        case Recap_speed::half:       return "1/2 speed";
        case Recap_speed::normal:     return "1x speed";
        case Recap_speed::twice:      return "2x speed";
        case Recap_speed::four_times: return "4x speed";
        default:                      return "?";
    }
}

auto get_rate(const Recap_speed speed) -> double
{
    switch (speed) {
        case Recap_speed::quarter:    return 0.25;
        case Recap_speed::half:       return 0.5;
        case Recap_speed::twice:      return 2.0;
        case Recap_speed::four_times: return 4.0;
        default:                      return 1.0;
    }
}

View_settings_store::View_settings_store(const std::filesystem::path& path, const Settings_repair repair)
    : m_path{path}
{
    Settings_reader reader{m_path};
    const auto read_display = [&reader](const char* const key, Mark_display& out_display) {
        read_choice(reader, key, Mark_display::on, Mark_display::off, out_display);
    };
    read_choice(reader, "animation", Animation_mode::on, Animation_mode::off, m_settings.animation);
    if (const std::optional<std::string> selection = reader.get_string("selection"); selection.has_value()) {
        m_settings.selection = (selection.value() == "blink") ? Selection_style::blink : Selection_style::pulse;
    }
    read_choice(reader, "sound", Sound_mode::on, Sound_mode::off, m_settings.sound);
    if (const std::optional<int64_t> volume = reader.get_integer("volume"); volume.has_value()) {
        m_settings.volume = static_cast<int>(std::clamp<int64_t>(volume.value(), 0, 100));
    }
    read_choice(reader, "press_vibration", Press_vibration::on, Press_vibration::off, m_settings.press_vibration);
    if (const std::optional<int64_t> strength = reader.get_integer("vibration_strength"); strength.has_value()) {
        m_settings.vibration_strength = static_cast<int>(std::clamp<int64_t>(strength.value(), least_vibration_strength, 100));
    }
    read_display("move_point_marks", m_settings.move_marks);
    read_display("health_bars",      m_settings.health_bars);
    read_display("fuel_range",       m_settings.fuel_range);
    read_display("city_production",  m_settings.production);
    read_display("city_names",       m_settings.city_names);
    read_display("svg_icons",        m_settings.svg_icons);
    if (const std::optional<int64_t> grid = reader.get_integer("grid"); grid.has_value()) {
        m_settings.grid = static_cast<Grid_display>(std::clamp<int64_t>(grid.value(), 0, static_cast<int64_t>(Grid_display::second)));
    }
    read_choice(reader, "fuel_warning",             Fuel_warning::on,     Fuel_warning::off,    m_settings.fuel_warning);
    read_choice(reader, "move_gestures",            Move_gestures::on,    Move_gestures::off,   m_settings.move_gestures);
    read_choice(reader, "play_recap_at_turn_start", Recap_start::at_once, Recap_start::by_hand, m_settings.recap_start);
    if (const std::optional<std::string> recap_speed = reader.get_string("recap_speed"); recap_speed.has_value()) {
        for (int i = 0; i < recap_speed_count; ++i) {
            const Recap_speed speed = static_cast<Recap_speed>(i);
            if (recap_speed.value() == c_str(speed)) {
                m_settings.recap_speed = speed;
            }
        }
    }
    if (const std::optional<float> font_size = reader.get_float("ui_font_size"); font_size.has_value()) {
        m_settings.ui_font_size = std::clamp(font_size.value(), smallest_ui_font_size, largest_ui_font_size);
    }
    if (const std::optional<std::string> tile_set = reader.get_string("tile_set"); tile_set.has_value() && !tile_set.value().empty()) {
        m_settings.tile_set = tile_set.value();
    }
    m_repair         = reader.finish();
    m_saved_settings = m_settings;
    if ((m_repair == Settings_repair::write_anew) && (repair == Settings_repair::write_anew)) {
        write();
    }
}

void View_settings_store::set(const View_settings& settings)
{
    m_settings = settings;
}

void View_settings_store::save()
{
    if ((m_settings != m_saved_settings) && (m_repair != Settings_repair::never_write)) {
        write();
    }
}

void View_settings_store::write()
{
    const nlohmann::json json{
        {"version",   settings_file_version},
        {"animation", m_settings.animation == Animation_mode::on},
        {"selection", (m_settings.selection == Selection_style::blink) ? "blink" : "pulse"},
        {"sound",     m_settings.sound == Sound_mode::on},
        {"volume",    m_settings.volume},
        {"press_vibration",    m_settings.press_vibration == Press_vibration::on},
        {"vibration_strength", m_settings.vibration_strength},
        {"move_point_marks", m_settings.move_marks  == Mark_display::on},
        {"health_bars",      m_settings.health_bars == Mark_display::on},
        {"fuel_range",       m_settings.fuel_range  == Mark_display::on},
        {"city_production",  m_settings.production  == Mark_display::on},
        {"city_names",       m_settings.city_names  == Mark_display::on},
        {"svg_icons",        m_settings.svg_icons   == Mark_display::on},
        {"grid",             static_cast<int>(m_settings.grid)},
        {"fuel_warning",        m_settings.fuel_warning == Fuel_warning::on},
        {"move_gestures",       m_settings.move_gestures == Move_gestures::on},
        {"play_recap_at_turn_start", m_settings.recap_start == Recap_start::at_once},
        {"recap_speed",         c_str(m_settings.recap_speed)},
        {"ui_font_size",        m_settings.ui_font_size},
        {"tile_set",            m_settings.tile_set}
    };
    std::error_code error;
    std::filesystem::create_directories(m_path.parent_path(), error);
    if (error || !erhe::file::write_file_via_temp(m_path, json.dump(1, ' ', false, nlohmann::json::error_handler_t::replace))) {
        log_session->warn("The settings of the map could not be stored for the next time");
        erhe::file::add_file_notice("The settings of the map could not be stored for the next time");
        return;
    }
    m_saved_settings = m_settings;
}

auto View_settings_store::get() const -> const View_settings&
{
    return m_settings;
}

} // namespace power_deluxe
