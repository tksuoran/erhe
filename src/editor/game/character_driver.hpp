#pragma once

#include "game/bot_types.hpp"

#include <glm/glm.hpp>

#include <optional>
#include <span>

namespace editor {

class Character_input;
class Character_state;

// What a driver says of itself for get_character_state and the visualization.
class Character_driver_description
{
public:
    const char*               name{"none"}; // scripted, player or bot
    std::optional<Bot_report> bot {};
};

// Fills a character's input once per fixed step, before Character_controller::update_fixed_step().
class Character_driver
{
public:
    virtual ~Character_driver() noexcept = default;

    // dt: the fixed step about to run, seconds.
    virtual void update(const Character_state& state, float dt, Character_input& input) = 0;

    // The character was placed elsewhere (a teleport).
    virtual void on_teleported() {}
    // The scene's installed navigation mesh changed.
    virtual void on_navigation_changed() {}

    // position: the character's feet now.
    virtual void describe(const glm::vec3& position, Character_driver_description& out_description) const = 0;
    // The corners of the path the driver follows; empty without one.
    [[nodiscard]] virtual auto get_path_corners() const -> std::span<const glm::vec3> { return {}; }
};

} // namespace editor
