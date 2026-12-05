#include "erhe_scene_renderer/sdf_raymarch_interface.hpp"
#include "erhe_scene_renderer/buffer_binding_points.hpp"
#include "erhe_verify/verify.hpp"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cstring>

namespace erhe::scene_renderer {

Sdf_raymarch_interface::Sdf_raymarch_interface(erhe::graphics::Device& graphics_device)
    : sdf_parameters_block{
        graphics_device,
        {
            .name          = "sdf_parameters",
            .binding_point = sdf_parameters_buffer_binding_point,
            .type          = erhe::graphics::Shader_resource::Type::shader_storage_block,
            .readonly      = true
        }
    }
    , sdf_draw_block{
        graphics_device,
        {
            .name          = "sdf_draw",
            .binding_point = sdf_draw_buffer_binding_point,
            .type          = erhe::graphics::Shader_resource::Type::shader_storage_block,
            .readonly      = true
        }
    }
    , sdf_buffer_block{
        graphics_device,
        {
            .name          = "sdf_buffer",
            .binding_point = sdf_buffer_binding_point,
            .type          = erhe::graphics::Shader_resource::Type::shader_storage_block,
            .readonly      = true
        }
    }
    , sdf_draw_offsets{
        .clip_from_local   = sdf_draw_block.add_mat4 ("clip_from_local"  )->get_offset_in_parent(),
        .local_from_clip   = sdf_draw_block.add_mat4 ("local_from_clip"  )->get_offset_in_parent(),
        .world_from_local  = sdf_draw_block.add_mat4 ("world_from_local" )->get_offset_in_parent(),
        .normal_from_local = sdf_draw_block.add_mat4 ("normal_from_local")->get_offset_in_parent(),
        .camera_local      = sdf_draw_block.add_vec4 ("camera_local"     )->get_offset_in_parent(),
        .box_min_step      = sdf_draw_block.add_vec4 ("box_min_step"     )->get_offset_in_parent(),
        .box_max_shrink    = sdf_draw_block.add_vec4 ("box_max_shrink"   )->get_offset_in_parent(),
        .depth_mode        = sdf_draw_block.add_vec4 ("depth_mode"       )->get_offset_in_parent(),
        .material_slots    = sdf_draw_block.add_uvec4("material_slots", 2)->get_offset_in_parent(),
        .caster_mode       = sdf_draw_block.add_vec4 ("caster_mode"      )->get_offset_in_parent(),
        .id                = sdf_draw_block.add_uvec4("id"               )->get_offset_in_parent()
    }
{
    sdf_parameters_block.add_vec4("slots", parameter_slot_count);
    sdf_buffer_block.add_uint("words", erhe::graphics::Shader_resource::unsized_array);
}

void write_sdf_draw(const Sdf_raymarch_interface& sdf_interface, const std::span<std::byte> span, const Sdf_draw_values& values)
{
    const Sdf_draw_offsets& offsets    = sdf_interface.sdf_draw_offsets;
    const std::size_t       byte_count = sdf_interface.sdf_draw_block.get_size_bytes();
    ERHE_VERIFY(span.size() >= byte_count);

    const glm::mat4 clip_from_local = values.clip_from_world * values.world_from_local;
    const glm::mat4 local_from_clip = glm::inverse(clip_from_local);
    const glm::mat3 linear{values.world_from_local};
    const glm::mat4 normal_from_local{glm::transpose(glm::inverse(linear))};
    const float     largest_scale = std::max(glm::length(linear[0]), std::max(glm::length(linear[1]), glm::length(linear[2])));
    const glm::vec4 camera_local  = glm::inverse(values.world_from_local) * values.camera_world;
    const glm::vec4 box_min_step  {values.box_min, values.step_scale};
    const glm::vec4 box_max_shrink{values.box_max, values.box_shrink};
    const glm::vec4 depth_mode{
        (values.depth_range == erhe::math::Depth_range::negative_one_to_one) ? 1.0f : 0.0f,
        values.reverse_depth ? 1.0f : 0.0f,
        static_cast<float>(values.max_steps),
        largest_scale
    };
    const glm::vec4 caster_mode{values.caster_depth_clamp ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f};

    std::byte* const data = span.data();
    std::memset(data, 0, byte_count);
    std::memcpy(data + offsets.clip_from_local,   glm::value_ptr(clip_from_local),         sizeof(glm::mat4));
    std::memcpy(data + offsets.local_from_clip,   glm::value_ptr(local_from_clip),         sizeof(glm::mat4));
    std::memcpy(data + offsets.world_from_local,  glm::value_ptr(values.world_from_local), sizeof(glm::mat4));
    std::memcpy(data + offsets.normal_from_local, glm::value_ptr(normal_from_local),       sizeof(glm::mat4));
    std::memcpy(data + offsets.camera_local,      glm::value_ptr(camera_local),            sizeof(glm::vec4));
    std::memcpy(data + offsets.box_min_step,      glm::value_ptr(box_min_step),            sizeof(glm::vec4));
    std::memcpy(data + offsets.box_max_shrink,    glm::value_ptr(box_max_shrink),          sizeof(glm::vec4));
    std::memcpy(data + offsets.depth_mode,        glm::value_ptr(depth_mode),              sizeof(glm::vec4));
    std::memcpy(data + offsets.material_slots,    values.material_slots.data(),            sizeof(values.material_slots));
    std::memcpy(data + offsets.caster_mode,       glm::value_ptr(caster_mode),             sizeof(glm::vec4));
    const glm::uvec4 id{values.id, 0u, 0u, 0u};
    std::memcpy(data + offsets.id,                glm::value_ptr(id),                      sizeof(glm::uvec4));
}

} // namespace erhe::scene_renderer
