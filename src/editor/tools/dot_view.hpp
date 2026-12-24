#pragma once

#include "erhe_renderer/primitive_renderer.hpp"

#include <glm/glm.hpp>

#include <vector>

namespace editor {

class App_context;
class Render_context;

// How large a length in the world is on the screen of a view, for dots and lines with a width in pixels.
class Dot_view
{
public:
    // Logical pixels of a unit length across the view at a place; 0 behind the eye.
    [[nodiscard]] auto get_pixels(const glm::vec3& position) const -> float;

    [[nodiscard]] auto is_in_view(const glm::vec3& position) const -> bool;

    // The half width in the world of a line of Primitive_renderer::set_thickness(thickness) at a place.
    [[nodiscard]] auto get_line_radius(float thickness, const glm::vec3& position) const -> float;

    // A disc of a radius in the world; nothing behind the eye.
    void append(const glm::vec3& position, float radius, std::vector<erhe::renderer::Dot>& out) const;

    glm::mat4 clip_from_world  {1.0f};
    float     pixels           {0.0f}; // logical, of a unit length across the view where the clip space w is 1
    float     world_line_factor{0.0f}; // of the half width of a line whose thickness is a size in the world
};

[[nodiscard]] auto make_dot_view(const App_context& context, const Render_context& render_context) -> Dot_view;

// How far something of a radius at a place on a surface moves along the view ray, as a fraction of the way to the eye, for
// the surface with this unit normal not to cut it; 0 on a surface that faces away, which hides it.
[[nodiscard]] auto get_surface_lift(const glm::vec3& to_eye, const glm::vec3& normal, float radius) -> float;

} // namespace editor
