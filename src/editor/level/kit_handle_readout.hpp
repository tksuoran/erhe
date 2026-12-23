#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <span>

// Where the readout of a viewport handle goes, in pixels of the viewport (doc/editor/level_tools.md "Parameter handles").
namespace editor {

class Kit_readout_line
{
public:
    glm::vec2 a{0.0f};
    glm::vec2 b{0.0f};
};

// What the readout keeps clear of; add_line() beyond the capacity is a programming error.
class Kit_readout_obstacles
{
public:
    static constexpr std::size_t capacity = 72;

    void add_line(const glm::vec2& a, const glm::vec2& b);

    [[nodiscard]] auto get_lines() const -> std::span<const Kit_readout_line>;

private:
    std::array<Kit_readout_line, capacity> m_lines;
    std::size_t                            m_count{0};
};

class Kit_readout_box
{
public:
    glm::vec2 lo{0.0f};
    glm::vec2 hi{0.0f};
};

class Kit_readout_place
{
public:
    Kit_readout_box box;               // of the text where it goes by default, its margins included
    float           left_shift{0.0f};  // takes it to the other side of its anchor; negative
    float           step      {1.0f};  // of the search up and down
    Kit_readout_box bounds;            // of the viewport
};

[[nodiscard]] auto is_on_line(const Kit_readout_box& box, const Kit_readout_line& line) -> bool;

// The shift of the box that is clear of every obstacle: none when it is clear where it is, else the least one up or
// down, on its own side of the anchor before the other; none when no place in the viewport is clear.
[[nodiscard]] auto get_clear_shift(const Kit_readout_place& place, std::span<const Kit_readout_line> obstacles) -> glm::vec2;

} // namespace editor
