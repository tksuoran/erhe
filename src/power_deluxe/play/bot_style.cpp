#include "bot_style.hpp"

namespace power_deluxe {

namespace {

constexpr uint64_t style_step = 5; // has no common factor with bot_style_count, so that seeds in a row go through all styles

}

auto c_str(const Bot_style style) -> const char*
{
    switch (style) {
        case Bot_style::balanced:     return "balanced";
        case Bot_style::pioneer:      return "pioneer";
        case Bot_style::builder:      return "builder";
        case Bot_style::raider:       return "raider";
        case Bot_style::guardian:     return "guardian";
        case Bot_style::air_marshal:  return "air_marshal";
        case Bot_style::tank_general: return "tank_general";
        case Bot_style::bombardier:   return "bombardier";
        case Bot_style::admiral:      return "admiral";
    }
    return "?";
}

auto get_label(const Bot_style style) -> const char*
{
    switch (style) {
        case Bot_style::balanced:     return "Balanced";
        case Bot_style::pioneer:      return "Pioneer";
        case Bot_style::builder:      return "Builder";
        case Bot_style::raider:       return "Raider";
        case Bot_style::guardian:     return "Guardian";
        case Bot_style::air_marshal:  return "Air Marshal";
        case Bot_style::tank_general: return "Tank General";
        case Bot_style::bombardier:   return "Bombardier";
        case Bot_style::admiral:      return "Admiral";
    }
    return "?";
}

auto get_description(const Bot_style style) -> const char*
{
    switch (style) {
        case Bot_style::balanced:     return "Fights and expands without a leaning";
        case Bot_style::pioneer:      return "Looks for free cities early, with many cheap units";
        case Bot_style::builder:      return "Defends each city and builds fields first: expands slowly, an easy opponent";
        case Bot_style::raider:       return "Attacks early and often, with small groups";
        case Bot_style::guardian:     return "Keeps defenders in its cities and attacks with large groups";
        case Bot_style::air_marshal:  return "Makes many aircraft";
        case Bot_style::tank_general: return "Makes many tanks";
        case Bot_style::bombardier:   return "Makes many siege guns";
        case Bot_style::admiral:      return "Makes many ships";
    }
    return "?";
}

auto get_style_label(const std::string& name) -> std::string
{
    const std::optional<Bot_style> style = parse_bot_style(name);
    return style.has_value() ? std::string{get_label(style.value())} : name;
}

auto parse_bot_style(const std::string_view name) -> std::optional<Bot_style>
{
    for (unsigned int i = 0; i < bot_style_count; ++i) {
        if (name == c_str(static_cast<Bot_style>(i))) {
            return static_cast<Bot_style>(i);
        }
    }
    return std::nullopt;
}

auto make_style_settings(const Bot_style style) -> Bot_settings
{
    Bot_settings settings;
    switch (style) {
        case Bot_style::balanced: {
            break;
        }
        case Bot_style::pioneer: {
            settings.explorers        = 5;
            settings.capturers        = Capturer_policy::cheapest;
            settings.exploring        = Explore_policy::outward;
            settings.cities_per_scout = 3;
            break;
        }
        case Bot_style::builder: {
            settings.garrison           = Garrison_policy::always;
            settings.cities_per_builder = 2;
            settings.builder_turns      = 8;
            settings.builder_ratio      = 1.0;
            settings.field_distance     = 12;
            break;
        }
        case Bot_style::raider: {
            settings.least_value       = 0.25;
            settings.siege_groups      = 2;
            settings.siege_fighters    = 3;
            settings.siege_force_ratio = 1.2;
            settings.gather_turns      = 1;
            settings.wait_distance     = 2;
            break;
        }
        case Bot_style::guardian: {
            settings.garrison          = Garrison_policy::after_contact;
            settings.threat_distance   = 8;
            settings.siege_force_ratio = 2.0;
            break;
        }
        case Bot_style::air_marshal: {
            settings.air_bias = 2.5;
            break;
        }
        case Bot_style::tank_general: {
            settings.armor_bias = 2.0;
            break;
        }
        case Bot_style::bombardier: {
            settings.gun_bias   = 2.5;
            settings.siege_guns = 4;
            break;
        }
        case Bot_style::admiral: {
            settings.sea_bias = 2.5;
            settings.carriers = Carrier_policy::air_base;
            settings.escorts  = Escort_policy::warships;
            break;
        }
    }
    return settings;
}

auto get_bot_style(const uint64_t seed) -> Bot_style
{
    return static_cast<Bot_style>(((seed % bot_style_count) * style_step) % bot_style_count);
}

} // namespace power_deluxe
