#include "tools/dot_view.hpp"

#include "app_context.hpp"
#include "renderers/render_context.hpp"
#include "scene/scene_view.hpp"

#include "erhe_scene/camera.hpp"
#include "erhe_scene/projection.hpp"
#include "erhe_window/window.hpp"

#include <algorithm>
#include <cmath>

namespace editor {

auto Dot_view::get_pixels(const glm::vec3& position) const -> float
{
    const float w = (clip_from_world * glm::vec4{position, 1.0f}).w;
    return (w > 0.0f) ? (pixels / w) : 0.0f;
}

auto Dot_view::is_in_view(const glm::vec3& position) const -> bool
{
    const glm::vec4 clip = clip_from_world * glm::vec4{position, 1.0f};
    return (clip.w > 0.0f) && (std::abs(clip.x) <= clip.w) && (std::abs(clip.y) <= clip.w);
}

auto Dot_view::get_line_radius(const float thickness, const glm::vec3& position) const -> float
{
    if (thickness > 0.0f) {
        return 0.5f * thickness * world_line_factor;
    }
    const float scale = get_pixels(position);
    return (scale > 0.0f) ? (-0.5f * thickness / scale) : 0.0f;
}

void Dot_view::append(const glm::vec3& position, const float radius, std::vector<erhe::renderer::Dot>& out) const
{
    const float scale = get_pixels(position);
    if (scale > 0.0f) {
        out.push_back(erhe::renderer::Dot{.position = position, .diameter = -2.0f * radius * scale});
    }
}

auto make_dot_view(const App_context& context, const Render_context& render_context) -> Dot_view
{
    Dot_view view{};
    if (render_context.camera == nullptr) {
        return view;
    }
    view.clip_from_world = render_context.camera->projection_transforms(
        render_context.viewport, render_context.scene_view.get_reverse_depth(), render_context.scene_view.get_depth_range(), render_context.scene_view.get_conventions()
    ).clip_from_world.get_matrix();
    const glm::vec3 up             {view.clip_from_world[0][1], view.clip_from_world[1][1], view.clip_from_world[2][1]};
    const float     physical_pixels{0.5f * static_cast<float>(render_context.viewport.height) * glm::length(up)};
    // The headset draws its lines with a pixel scale of 1 (erhe::renderer::View::pixel_scale).
    const bool is_in_viewport = render_context.scene_view.as_viewport_scene_view() != nullptr;
    view.pixels = physical_pixels / (is_in_viewport ? context.context_window->get_scale_factor() : 1.0f);
    // As get_line_width() in res/shaders/compute_before_line.comp.
    const erhe::scene::Projection::Fov_sides fov_sides = render_context.camera->projection()->get_fov_sides(render_context.viewport);
    view.world_line_factor = static_cast<float>(render_context.viewport.width) / (1024.0f * (fov_sides.right - fov_sides.left) * physical_pixels);
    return view;
}

auto get_surface_lift(const glm::vec3& to_eye, const glm::vec3& normal, const float radius) -> float
{
    const float distance = glm::length(to_eye);
    const float cosine   = (distance > 0.0f) ? (glm::dot(normal, to_eye) / distance) : 0.0f;
    if (!(cosine > 0.0f)) {
        return 0.0f;
    }
    const float slope = std::clamp(std::sqrt(std::max(0.0f, 1.0f - (cosine * cosine))) / cosine, 1.0f, 8.0f);
    return std::min(1.5f * radius * slope / distance, 0.5f);
}

} // namespace editor
