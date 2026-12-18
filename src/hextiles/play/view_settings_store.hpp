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

// How this user wants to see the map
class View_settings
{
public:
    Animation_mode  animation{Animation_mode::on};
    Selection_style selection{Selection_style::pulse};

    auto operator==(const View_settings& other) const -> bool = default;
};

// Keeps them in one file after the program ends; what can not be read is the default
class View_settings_store
{
public:
    explicit View_settings_store(const std::filesystem::path& path);

    void set(const View_settings& settings);

    [[nodiscard]] auto get() const -> const View_settings&;

private:
    std::filesystem::path m_path;
    View_settings         m_settings;
};

} // namespace hextiles
