#include "erhe_scene_renderer/sdf_raymarch_interface.hpp"
#include "erhe_scene_renderer/buffer_binding_points.hpp"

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
        .caster_mode       = sdf_draw_block.add_vec4 ("caster_mode"      )->get_offset_in_parent()
    }
{
    sdf_parameters_block.add_vec4("slots", parameter_slot_count);
    sdf_buffer_block.add_uint("words", erhe::graphics::Shader_resource::unsized_array);
}

} // namespace erhe::scene_renderer
