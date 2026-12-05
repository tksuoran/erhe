#pragma once

#include "erhe_graphics/shader_resource.hpp"

#include <cstddef>

namespace erhe::graphics { class Device; }

namespace erhe::scene_renderer {

// Offsets of the sdf_draw block members.
class Sdf_draw_offsets
{
public:
    std::size_t clip_from_local  {0}; // mat4
    std::size_t local_from_clip  {0}; // mat4
    std::size_t world_from_local {0}; // mat4
    std::size_t normal_from_local{0}; // mat4, inverse transpose of world_from_local's 3x3, padded
    std::size_t camera_local     {0}; // vec4
    std::size_t box_min_step     {0}; // vec4
    std::size_t box_max_shrink   {0}; // vec4
    std::size_t depth_mode       {0}; // vec4 x: depth range, y: reverse depth, z: step budget, w: largest node scale
    std::size_t material_slots   {0}; // uvec4[2], the material slot of each id 0 - 7
    std::size_t caster_mode      {0}; // vec4 x: 1 when a shadow caster pass depth clamps; read by the caster forms only
};

// The blocks of the VARIANT_SDF_RAYMARCH variant of the standard shader
// (doc/erhe/shader_variants.md "SDF raymarch"); Program_interface::make_prototype()
// declares them in place of the blocks whose binding points they take.
class Sdf_raymarch_interface
{
public:
    explicit Sdf_raymarch_interface(erhe::graphics::Device& graphics_device);

    // Equal to erhe::sdf::sdf_glsl_parameter_capacity, which this library does not link.
    static constexpr std::size_t parameter_slot_count = 256;
    // The define a caller adds for a program whose emitted source reads sdf_buffer.
    static constexpr const char* c_buffer_define = "ERHE_SDF_RAYMARCH_BUFFER";

    erhe::graphics::Shader_resource sdf_parameters_block; // vec4 slots[parameter_slot_count]
    erhe::graphics::Shader_resource sdf_draw_block;
    erhe::graphics::Shader_resource sdf_buffer_block;     // uint words[]
    Sdf_draw_offsets                sdf_draw_offsets;
};

} // namespace erhe::scene_renderer
