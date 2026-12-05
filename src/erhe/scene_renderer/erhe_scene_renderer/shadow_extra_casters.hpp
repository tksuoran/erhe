#pragma once

#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_math/aabb.hpp"
#include "erhe_math/coordinate_conventions.hpp"
#include "erhe_math/viewport.hpp"
#include "erhe_scene/light.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

namespace erhe::graphics {
    class Color_blend_state;
    class Render_command_encoder;
    class Render_pass;
}

namespace erhe::scene_renderer {

// Which map a Shadow_extra_caster_pass draws into.
enum class Shadow_extra_caster_map : unsigned int
{
    map_2d,   // a directional or spot light's 2D layer (depth technique)
    cube_face // one face of a point light's R32F distance cube
};

// One shadow pass an IShadow_extra_casters draws into (doc/erhe/shadows.md
// "Extra shadow casters"). The pass's render pass has begun, and its encoder
// holds the pass's binds: bind group layout, camera block (the light camera,
// or the cube face camera), light and control blocks, joints, material set.
class Shadow_extra_caster_pass
{
public:
    erhe::graphics::Render_command_encoder&        encoder;
    erhe::graphics::Render_pass*                   render_pass{nullptr};
    erhe::math::Viewport                           viewport{};
    erhe::math::Viewport                           scissor{};
    Shadow_extra_caster_map                        map{Shadow_extra_caster_map::map_2d};
    erhe::scene::Light_type                        light_type{erhe::scene::Light_type::directional};
    // map_2d: the pass's light projection (Light_projection_transforms::clip_from_world); cube_face: the face
    // camera's, with the face's conventions.
    glm::mat4                                      clip_from_world{1.0f};
    // cube_face: the light position, the face (+X -X +Y -Y +Z -Z) and the light range.
    glm::vec3                                      light_position{0.0f};
    int                                            face{0};
    float                                          range{0.0f};
    bool                                           reverse_depth{true};
    erhe::math::Depth_range                        depth_range{erhe::math::Depth_range::zero_to_one};
    // The pass's conventions (a cube face's are counter-flipped, make_cube_conventions()).
    erhe::math::Coordinate_conventions             conventions{};
    // map_2d of a directional light under Shadow_frustum_fit_settings::depth_clamp.
    bool                                           depth_clamp{false};
    // The occluder draws' color blend of this pass (the tint and cube maps are color attachments).
    const erhe::graphics::Color_blend_state*       color_blend{nullptr};
    const erhe::graphics::Color_blend_attachments* color_blend_attachments{nullptr};
};

enum class Shadow_extra_caster_result : unsigned int
{
    complete,
    pending // a program was not ready: the pass is drawn again next frame
};

// Shadow casters that are not meshes of the shadow draw lists (the editor's
// raymarched SDFs), drawn by Shadow_renderer into the depth technique's 2D
// layers and point cube faces after the pass's occluders
// (Shadow_renderer::Render_parameters::extra_casters). Render thread.
class IShadow_extra_casters
{
public:
    virtual ~IShadow_extra_casters() noexcept;
    // Changes when any caster's shape, material set or transform does.
    [[nodiscard]] virtual auto get_serial() const -> uint64_t = 0;
    // Appended; the caller owns and clears the vector.
    virtual void get_world_bounds(std::vector<erhe::math::Aabb>& out) const = 0;
    [[nodiscard]] virtual auto draw(const Shadow_extra_caster_pass& pass) -> Shadow_extra_caster_result = 0;
};

} // namespace erhe::scene_renderer
