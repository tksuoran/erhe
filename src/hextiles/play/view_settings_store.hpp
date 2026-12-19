#pragma once

#include <filesystem>

namespace hextiles {

enum class Animation_mode : unsigned int {
    off = 0, // the map shows each view at once
    on
};

enum class Selection_style : unsigned int {
    blink = 0,
    pulse
};

enum class Sound_mode : unsigned int {
    off = 0,
    on
};

// Of what is drawn on the map besides the units
enum class Mark_display : unsigned int {
    off = 0,
    on
};

// How this user wants to see and hear the map
class View_settings
{
public:
    Animation_mode  animation{Animation_mode::on};
    Selection_style selection{Selection_style::pulse};
    Sound_mode      sound    {Sound_mode::on};
    int             volume   {70}; // in percent
    Mark_display    move_marks {Mark_display::on}; // on units that can still move
    Mark_display    health_bars{Mark_display::on};
    Mark_display    fuel_range {Mark_display::on}; // of the selected unit
    Mark_display    production {Mark_display::on}; // of cities
    Mark_display    city_names {Mark_display::on};
    Mark_display    svg_icons  {Mark_display::off}; // for the units, in place of the images of the tileset

    auto operator==(const View_settings& other) const -> bool = default;
};

// Keeps them in one file after the program ends; what can not be read is the default
class View_settings_store
{
public:
    explicit View_settings_store(const std::filesystem::path& path);

    void set (const View_settings& settings);
    void save(); // writes the file when they have changed since

    [[nodiscard]] auto get() const -> const View_settings&;

private:
    std::filesystem::path m_path;
    View_settings         m_settings;
    View_settings         m_saved_settings;
};

} // namespace hextiles
