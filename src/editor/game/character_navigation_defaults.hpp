#pragma once

#include "game/character_settings.hpp"

namespace erhe::property { class Dependency_object; }

namespace editor {

// The radius, height, max_slope and max_climb a character node of a scene defaults to: its navigation agent's values.
[[nodiscard]] auto get_character_navigation_defaults(const erhe::property::Dependency_object& object) -> Character_settings;

} // namespace editor
