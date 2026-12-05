#include "erhe_scene_renderer/program_interface.hpp"
#include "erhe_graphics/shader_source_cache.hpp"
#include "erhe_scene_renderer/buffer_binding_points.hpp"
#include "erhe_scene_renderer/light_cluster.hpp"
#include "erhe_scene_renderer/scene_renderer_log.hpp"
#include "erhe_scene_renderer/wind_spectrum.hpp"
#include "erhe_scene/wind_response.hpp"
#include "erhe_primitive/wind_vertex_encoding.hpp"

#include "erhe_graphics/bind_group_layout.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_file/file.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <array>
#include <string>

namespace erhe::graphics { class Vertex_attribute; }

namespace erhe::scene_renderer {

using erhe::graphics::Vertex_attribute;

Program_interface::Program_interface(
    erhe::graphics::Device&   graphics_device,
    Mesh_memory&              mesh_memory,
    Program_interface_config& config
)
    : graphics_device{graphics_device}
    , fragment_outputs{
        erhe::graphics::Fragment_output{
            .name     = "out_color",
            .type     = erhe::graphics::Glsl_type::float_vec4,
            .location = 0
        }
    }
    , shadow_tint_fragment_outputs{
        erhe::graphics::Fragment_output{.name = "out_tint_color", .type = erhe::graphics::Glsl_type::float_vec4, .location = 0},
        erhe::graphics::Fragment_output{.name = "out_tint_depth", .type = erhe::graphics::Glsl_type::float_vec4, .location = 1}
    }
    , shadow_tint_after_map_fragment_outputs{
        erhe::graphics::Fragment_output{.name = "out_color",      .type = erhe::graphics::Glsl_type::float_vec4, .location = 0},
        erhe::graphics::Fragment_output{.name = "out_tint_color", .type = erhe::graphics::Glsl_type::float_vec4, .location = 1},
        erhe::graphics::Fragment_output{.name = "out_tint_depth", .type = erhe::graphics::Glsl_type::float_vec4, .location = 2}
    }
    , mesh_memory        {mesh_memory}
    , config             {config}
    , camera_interface   {graphics_device, config.max_camera_count, config.view_count}
    , cube_interface     {graphics_device}
    , glyph_interface    {graphics_device}
    , joint_interface    {graphics_device, config.max_joint_count}
    , light_interface    {graphics_device, config.max_light_count, config.light_cluster}
    , material_interface {graphics_device, config.max_material_count}
    , primitive_interface{graphics_device, config.max_primitive_count}
    , pvs_layered_interface{graphics_device}
    , sdf_raymarch_interface{graphics_device}
    , overdraw_count_block{
        graphics_device,
        erhe::graphics::Shader_resource::Block_create_info{
            .name          = "overdraw_count",
            .binding_point = overdraw_count_buffer_binding_point,
            .type          = erhe::graphics::Shader_resource::Type::shader_storage_block
        }
    }
{
    overdraw_count_block.add_uint("counts", erhe::graphics::Shader_resource::unsized_array);

    // Every shader source is in memory before the first program is built.
    for (const std::filesystem::path& shader_path : config.shader_paths) {
        graphics_device.get_shader_source_cache().preload(shader_path);
    }

    // Write clamped values back to config so callers see actual UBO limits
    config.max_camera_count    = static_cast<int>(camera_interface.max_camera_count);
    config.view_count      = static_cast<int>(camera_interface.view_count);
    config.max_joint_count     = static_cast<int>(joint_interface.max_joint_count);
    config.max_light_count     = static_cast<int>(light_interface.max_light_count);
    config.max_material_count  = static_cast<int>(material_interface.max_material_count);
    config.max_primitive_count = static_cast<int>(primitive_interface.max_primitive_count);

    // Create bind group layout describing the descriptor types for all
    // interface blocks plus the dedicated shadow samplers.
    auto to_binding_type = [](const erhe::graphics::Shader_resource& block) -> erhe::graphics::Binding_type {
        return (block.get_type() == erhe::graphics::Shader_resource::Type::shader_storage_block)
            ? erhe::graphics::Binding_type::storage_buffer
            : erhe::graphics::Binding_type::uniform_buffer;
    };
    // Per-buffer shader-stage visibility for the shared scene layout. Stages are
    // the union over every pipeline that binds this layout (forward, shadow, id,
    // sky, grid, tool, ...); the layout is bound only by vertex+fragment
    // pipelines (the line/edge geometry and compute paths use the separate
    // Content_wide_line_interface view block, not these blocks).
    using Stage = erhe::graphics::Shader_stage_flags;
    erhe::graphics::Bind_group_layout_create_info layout_create_info{
        .bindings = {
            // material: standard.frag/brdf_slice.frag shading, textured.vert.
            {.binding_point = material_buffer_binding_point,      .type = to_binding_type(material_interface.material_block),     .stage_flags = Stage::vertex | Stage::fragment},
            // light: lighting in standard.frag/erhe_light.glsl + shadow_debug.vert.
            {.binding_point = light_buffer_binding_point,         .type = to_binding_type(light_interface.light_block),          .stage_flags = Stage::vertex | Stage::fragment},
            // light_array: the lights of light_block (doc/plans/clustered_lights.md C3).
            {.binding_point = light_array_buffer_binding_point,   .type = to_binding_type(light_interface.light_array_block),    .stage_flags = Stage::vertex | Stage::fragment},
            // light_shadowed_array: the hot records of the shadow-mapped lights (the
            // shadow-mapped light loops in standard.frag, the distance caster).
            {.binding_point = light_shadowed_array_buffer_binding_point,     .type = to_binding_type(light_interface.light_shadowed_array_block),     .stage_flags = Stage::fragment},
            // light_shadow_world_array: the world-space shadow transforms (shadow_debug.vert, shader debug shadowmap_texels).
            {.binding_point = light_shadow_world_array_buffer_binding_point, .type = to_binding_type(light_interface.light_shadow_world_array_block), .stage_flags = Stage::vertex | Stage::fragment},
            // light_cluster: the light cluster lists standard.frag's clustered path reads (C3).
            {.binding_point = light_cluster_buffer_binding_point, .type = to_binding_type(light_interface.light_cluster_block),  .stage_flags = Stage::fragment},
            // light_control: depth_to_color.frag only.
            {.binding_point = light_control_buffer_binding_point, .type = to_binding_type(light_interface.light_control_block),  .stage_flags = Stage::fragment},
            // primitive: transforms in *.vert + material index / fields in *.frag.
            // sdf_draw of the SDF raymarch variant shares it (both stages).
            {.binding_point = primitive_buffer_binding_point,     .type = to_binding_type(primitive_interface.primitive_block),  .stage_flags = Stage::vertex | Stage::fragment},
            // camera: clip_from_world in *.vert + camera pos/exposure in *.frag.
            {.binding_point = camera_buffer_binding_point,        .type = to_binding_type(camera_interface.camera_block),        .stage_flags = Stage::vertex | Stage::fragment},
            // cube_instance/cube_control: Cube_renderer is unused/rotted; declare
            // vertex so the binding is valid (no shader reads these today).
            // sdf_buffer of the SDF raymarch variant shares cube_instance (fragment).
            {.binding_point = cube_instance_buffer_binding_point, .type = to_binding_type(cube_interface.cube_instance_block),   .stage_flags = Stage::vertex | Stage::fragment},
            {.binding_point = cube_control_buffer_binding_point,  .type = to_binding_type(cube_interface.cube_control_block),    .stage_flags = Stage::vertex},
            // joint: skinning in *.vert (erhe_skinning.glsl) only.
            {.binding_point = joint_buffer_binding_point,         .type = to_binding_type(joint_interface.joint_block),          .stage_flags = Stage::vertex},
            // glyph: grid axis-label coverage in grid.frag only; sdf_parameters
            // of the SDF raymarch variant shares it.
            {.binding_point = glyph_buffer_binding_point,         .type = to_binding_type(glyph_interface.glyph_block),          .stage_flags = Stage::fragment},
            // Binding 13 (buffer_binding_points.hpp) is shared: pvs_layered, the PVS
            // bake's layered buffer (standard.frag's PVS variants, bound by the bake's
            // passes only), or overdraw_count, the overdraw variants' per-pixel counts
            // (ERHE_OVERDRAW != 0, bound only for the passes that count). A program
            // declares at most one of them; both are fragment storage blocks.
            {.binding_point = pvs_layered_buffer_binding_point,   .type = to_binding_type(pvs_layered_interface.pvs_layered_block), .stage_flags = Stage::fragment},
            // The shadow samplers are wired in as immutable samplers in the
            // descriptor set layout. The Vulkan portability subset on
            // MoltenVK rejects comparison samplers via push descriptors
            // (VUID-VkDescriptorImageInfo-mutableComparisonSamplers-04450),
            // so the comparison op is baked at engine init from
            // Graphics_config::reverse_depth. The no-compare variant is also
            // immutable to keep the layout uniform; runtime
            // bind_shadow_samplers() calls write VK_NULL_HANDLE for the
            // sampler field on Vulkan, the layout supplies the actual sampler.
            {
                .binding_point     = c_texture_heap_slot_shadow_compare,
                .type              = erhe::graphics::Binding_type::combined_image_sampler,
                .sampler_aspect    = erhe::graphics::Sampler_aspect::depth,
                .name              = "s_shadow_compare",
                .glsl_type         = erhe::graphics::Glsl_type::sampler_2d_array_shadow,
                .is_texture_heap   = false,
                .immutable_sampler = &light_interface.shadow_sampler_compare,
                // Compared shadow lookups happen in the fragment stage (lighting).
                .stage_flags       = erhe::graphics::Shader_stage_flags::fragment
            },
            {
                // The same map with the linear compare sampler (the hardware's
                // 2x2 percentage-closer filter), read by the normal-offset
                // lookup (Shadow_bias_mode::normal_offset).
                .binding_point     = c_texture_heap_slot_shadow_compare_linear,
                .type              = erhe::graphics::Binding_type::combined_image_sampler,
                .sampler_aspect    = erhe::graphics::Sampler_aspect::depth,
                .name              = "s_shadow_compare_linear",
                .glsl_type         = erhe::graphics::Glsl_type::sampler_2d_array_shadow,
                .is_texture_heap   = false,
                .immutable_sampler = &light_interface.shadow_sampler_compare_linear,
                .stage_flags       = erhe::graphics::Shader_stage_flags::fragment
            },
            {
                .binding_point     = c_texture_heap_slot_shadow_no_compare,
                .type              = erhe::graphics::Binding_type::combined_image_sampler,
                .sampler_aspect    = erhe::graphics::Sampler_aspect::depth,
                .name              = "s_shadow_no_compare",
                .glsl_type         = erhe::graphics::Glsl_type::sampler_2d_array,
                .is_texture_heap   = false,
                .immutable_sampler = &light_interface.shadow_sampler_no_compare,
                // Raw shadow-depth reads happen in the fragment stage (lighting)
                // and in the vertex stage (the shadow-texel debug shader reads
                // textureSize/textureLod in shadow_debug.vert).
                .stage_flags       = erhe::graphics::Shader_stage_flags::vertex | erhe::graphics::Shader_stage_flags::fragment
            },
            {
                // Color-aspect distance map for Shadow_technique_mode::distance
                // (R32F light distances of the caster planes on the texel
                // centre rays; the receiver compares its own plane on the
                // same rays).
                .binding_point     = c_texture_heap_slot_shadow_distance,
                .type              = erhe::graphics::Binding_type::combined_image_sampler,
                .sampler_aspect    = erhe::graphics::Sampler_aspect::color,
                .name              = "s_shadow_distance",
                .glsl_type         = erhe::graphics::Glsl_type::sampler_2d_array,
                .is_texture_heap   = false,
                .immutable_sampler = &light_interface.shadow_sampler_no_compare,
                .stage_flags       = erhe::graphics::Shader_stage_flags::fragment
            },
            {
                // Color-aspect R32F cube-map array for omnidirectional
                // point-light shadows: stores radial distance from the light,
                // one cube (6 faces) per shadow-casting point light. The
                // receiver samples it by the fragment->light direction and
                // compares the raw distance (no comparison sampler).
                .binding_point     = c_texture_heap_slot_shadow_cube,
                .type              = erhe::graphics::Binding_type::combined_image_sampler,
                .sampler_aspect    = erhe::graphics::Sampler_aspect::color,
                .name              = "s_shadow_cube",
                .glsl_type         = erhe::graphics::Glsl_type::sampler_cube_map_array,
                .is_texture_heap   = false,
                .immutable_sampler = &light_interface.shadow_sampler_no_compare,
                .stage_flags       = erhe::graphics::Shader_stage_flags::fragment
            },
            {
                // Shadow tint maps (doc/erhe/shadows.md "Transparent
                // shadows"): the transmittance product in front of the
                // nearest occluder, linearly filtered.
                .binding_point     = c_texture_heap_slot_shadow_tint,
                .type              = erhe::graphics::Binding_type::combined_image_sampler,
                .sampler_aspect    = erhe::graphics::Sampler_aspect::color,
                .name              = "s_shadow_tint",
                .glsl_type         = erhe::graphics::Glsl_type::sampler_2d_array,
                .is_texture_heap   = false,
                .immutable_sampler = &light_interface.shadow_sampler_tint,
                .stage_flags       = erhe::graphics::Shader_stage_flags::fragment
            },
            {
                // The depth-like value of the tint caster nearest the light.
                .binding_point     = c_texture_heap_slot_shadow_tint_depth,
                .type              = erhe::graphics::Binding_type::combined_image_sampler,
                .sampler_aspect    = erhe::graphics::Sampler_aspect::color,
                .name              = "s_shadow_tint_depth",
                .glsl_type         = erhe::graphics::Glsl_type::sampler_2d_array,
                .is_texture_heap   = false,
                .immutable_sampler = &light_interface.shadow_sampler_no_compare,
                .stage_flags       = erhe::graphics::Shader_stage_flags::fragment
            },
            {
                .binding_point     = c_texture_heap_slot_shadow_cube_tint,
                .type              = erhe::graphics::Binding_type::combined_image_sampler,
                .sampler_aspect    = erhe::graphics::Sampler_aspect::color,
                .name              = "s_shadow_cube_tint",
                .glsl_type         = erhe::graphics::Glsl_type::sampler_cube_map_array,
                .is_texture_heap   = false,
                .immutable_sampler = &light_interface.shadow_sampler_tint,
                .stage_flags       = erhe::graphics::Shader_stage_flags::fragment
            },
            {
                .binding_point     = c_texture_heap_slot_shadow_cube_tint_depth,
                .type              = erhe::graphics::Binding_type::combined_image_sampler,
                .sampler_aspect    = erhe::graphics::Sampler_aspect::color,
                .name              = "s_shadow_cube_tint_depth",
                .glsl_type         = erhe::graphics::Glsl_type::sampler_cube_map_array,
                .is_texture_heap   = false,
                .immutable_sampler = &light_interface.shadow_sampler_no_compare,
                .stage_flags       = erhe::graphics::Shader_stage_flags::fragment
            },
            {
                // Baked lightmap atlas (doc/editor/lightmap_baking.md phase 5).
                // Bilinear color sampler; bound by Light_buffer::bind_lightmap
                // (baked atlas or 1x1 black fallback). The fragment shader
                // gates sampling on the per-primitive lightmap scale.
                .binding_point     = c_texture_heap_slot_lightmap,
                .type              = erhe::graphics::Binding_type::combined_image_sampler,
                .sampler_aspect    = erhe::graphics::Sampler_aspect::color,
                .name              = "s_lightmap",
                .glsl_type         = erhe::graphics::Glsl_type::sampler_2d,
                .is_texture_heap   = false,
                .immutable_sampler = &light_interface.lightmap_sampler,
                .stage_flags       = erhe::graphics::Shader_stage_flags::fragment
            },
            {
                // DDGI octahedral irradiance atlas (doc/editor/ddgi.md phase
                // 6). Bound by Light_buffer::bind_ddgi (probe atlas or 1x1
                // black fallback); the fragment shader gates sampling on
                // light_block.ddgi_counts.w.
                .binding_point     = c_texture_heap_slot_ddgi_irradiance,
                .type              = erhe::graphics::Binding_type::combined_image_sampler,
                .sampler_aspect    = erhe::graphics::Sampler_aspect::color,
                .name              = "s_ddgi_irradiance",
                .glsl_type         = erhe::graphics::Glsl_type::sampler_2d,
                .is_texture_heap   = false,
                .immutable_sampler = &light_interface.ddgi_sampler,
                .stage_flags       = erhe::graphics::Shader_stage_flags::fragment
            },
            {
                // DDGI octahedral mean / mean-squared distance atlas; the
                // Chebyshev visibility test reads it.
                .binding_point     = c_texture_heap_slot_ddgi_distance,
                .type              = erhe::graphics::Binding_type::combined_image_sampler,
                .sampler_aspect    = erhe::graphics::Sampler_aspect::color,
                .name              = "s_ddgi_distance",
                .glsl_type         = erhe::graphics::Glsl_type::sampler_2d,
                .is_texture_heap   = false,
                .immutable_sampler = &light_interface.ddgi_sampler,
                .stage_flags       = erhe::graphics::Shader_stage_flags::fragment
            },
            {
                // One texel per probe: relocation offset (xyz) and active
                // state (w). Read with texelFetch, so the sampler's filter
                // does not matter.
                .binding_point     = c_texture_heap_slot_ddgi_probe_data,
                .type              = erhe::graphics::Binding_type::combined_image_sampler,
                .sampler_aspect    = erhe::graphics::Sampler_aspect::color,
                .name              = "s_ddgi_probe_data",
                .glsl_type         = erhe::graphics::Glsl_type::sampler_2d,
                .is_texture_heap   = false,
                .immutable_sampler = &light_interface.ddgi_sampler,
                .stage_flags       = erhe::graphics::Shader_stage_flags::fragment
            },
        },
        .debug_label = "Scene renderer"
    };
    bind_group_layout = std::make_unique<erhe::graphics::Bind_group_layout>(graphics_device, layout_create_info);
}

namespace {

// A GLSL float literal that reads back as value.
[[nodiscard]] auto glsl_float(const float value) -> std::string
{
    std::string text = fmt::format("{}", value);
    if (text.find_first_of(".e") == std::string::npos) {
        text += ".0";
    }
    return text;
}

// A GLSL vec4 literal of four values.
[[nodiscard]] auto glsl_vec4(const std::array<float, 4>& values) -> std::string
{
    return fmt::format("vec4({}, {}, {}, {})", glsl_float(values[0]), glsl_float(values[1]), glsl_float(values[2]), glsl_float(values[3]));
}

} // anonymous namespace

void Program_interface::add_program_defines(std::vector<std::pair<std::string, std::string>>& defines) const
{
    defines.emplace_back("ERHE_SHADOW_MAPS", "1");
    defines.emplace_back("ERHE_GRID_LABELS", "1");
    // The light cluster header stride of light_cluster.data[] (light_cluster.hpp).
    defines.emplace_back("ERHE_LIGHT_CLUSTER_HEADER_UINT_COUNT", std::to_string(c_light_cluster_header_uint_count) + "u");
    // The wind motion constants of erhe_wind.glsl (erhe_scene/wind_response.hpp, erhe_primitive/wind_vertex_encoding.hpp).
    defines.emplace_back("ERHE_WIND_MAX_TIP_SHARE", glsl_float(erhe::scene::c_wind_max_tip_share));
    defines.emplace_back("ERHE_WIND_SWAY_GAIN",     glsl_float(erhe::scene::c_wind_sway_gain));
    defines.emplace_back("ERHE_WIND_LEAN_GAIN",     glsl_float(erhe::scene::c_wind_lean_gain));
    defines.emplace_back("ERHE_WIND_LEAN_SHARE",    glsl_float(erhe::scene::c_wind_lean_share));
    defines.emplace_back("ERHE_WIND_SWAY_SHARE",    glsl_float(erhe::scene::c_wind_sway_share));
    defines.emplace_back("ERHE_WIND_LEVEL1_MAX_TIP_SHARE", glsl_float(erhe::scene::c_wind_level1_max_tip_share));
    defines.emplace_back("ERHE_WIND_MAX_BRANCH_RESONANCE", glsl_float(erhe::primitive::c_wind_max_branch_resonance));
    defines.emplace_back("ERHE_WIND_GUST_WAVE_COUNT", std::to_string(c_wind_gust_wave_count));
    defines.emplace_back("ERHE_WIND_LEAF_WAVE_COUNT", std::to_string(c_wind_leaf_wave_count));
    defines.emplace_back("ERHE_WIND_LEAF_MAX_DEFLECTION", glsl_float(erhe::scene::c_wind_leaf_max_deflection));
    defines.emplace_back("ERHE_WIND_LEAF_MAX_ANGLE",      glsl_float(erhe::scene::c_wind_leaf_max_angle));
    defines.emplace_back("ERHE_WIND_LEAF_TORSION_GAIN",   glsl_float(erhe::scene::c_wind_leaf_torsion_gain));
    defines.emplace_back("ERHE_WIND_LEAF_PHASE_0", glsl_vec4(c_wind_leaf_signal_phases[0]));
    defines.emplace_back("ERHE_WIND_LEAF_PHASE_1", glsl_vec4(c_wind_leaf_signal_phases[1]));
    defines.emplace_back("ERHE_WIND_LEAF_PHASE_2", glsl_vec4(c_wind_leaf_signal_phases[2]));
}

auto Program_interface::make_prototype(
    erhe::graphics::Shader_stages_create_info&& in_create_info
) -> erhe::graphics::Shader_stages_prototype
{
    erhe::graphics::Shader_stages_create_info create_info = std::move(in_create_info);
    return make_prototype(create_info);
}

auto Program_interface::make_prototype(
    erhe::graphics::Shader_stages_create_info& create_info
) -> erhe::graphics::Shader_stages_prototype
{
    ERHE_PROFILE_FUNCTION();

    SPDLOG_LOGGER_TRACE(log_programs, "Programs::make_program({})", create_info.name);
    SPDLOG_LOGGER_TRACE(log_programs, "current directory is {}", std::filesystem::current_path().string());

    if (create_info.fragment_outputs == nullptr) {
        create_info.fragment_outputs = &fragment_outputs;
    }
    create_info.extra_include_paths = config.shader_paths;
    create_info.struct_types.push_back(&material_interface.material_struct);
    create_info.struct_types.push_back(&light_interface.light_struct);
    create_info.struct_types.push_back(&light_interface.light_shadowed_struct);
    create_info.struct_types.push_back(&light_interface.light_shadow_world_struct);
    create_info.struct_types.push_back(&camera_interface.camera_struct);
    create_info.struct_types.push_back(&cube_interface.cube_instance_struct);
    create_info.struct_types.push_back(&cube_interface.cube_control_struct);
    create_info.struct_types.push_back(&primitive_interface.primitive_struct);
    create_info.struct_types.push_back(&joint_interface.joint_struct);
    create_info.struct_types.push_back(&glyph_interface.glyph_meta_struct);
    // TODO: This will be (eventually) for compute shaders.
    // create_info.struct_types.push_back(&g_mesh_memory->get_vertex_data_in());
    // create_info.struct_types.push_back(&g_mesh_memory->get_vertex_data_out());
    create_info.add_interface_block(&material_interface.material_block);
    create_info.add_interface_block(&light_interface.light_block);
    create_info.add_interface_block(&light_interface.light_array_block);
    create_info.add_interface_block(&light_interface.light_shadowed_array_block);
    create_info.add_interface_block(&light_interface.light_shadow_world_array_block);
    create_info.add_interface_block(&light_interface.light_cluster_block);
    create_info.add_interface_block(&light_interface.light_control_block);
    // pvs_layered and overdraw_count share binding 13 (buffer_binding_points.hpp):
    // only the PVS variants declare the layered block and only the overdraw
    // variants declare the count block; every other program keeps its source
    // and bindings as without them, and no key carries both. The SDF raymarch
    // variant declares its blocks in place of primitive, glyph and cube_instance.
    bool declares_pvs_layered    = false;
    bool declares_overdraw_count = false;
    bool declares_sdf_raymarch   = false;
    bool declares_sdf_buffer     = false;
    for (const std::pair<std::string, std::string>& define : create_info.defines) {
        if ((define.first == "ERHE_VARIANT_PVS_DEPTH") || (define.first == "ERHE_VARIANT_PVS_ID")) {
            declares_pvs_layered = true;
        } else if ((define.first == "ERHE_OVERDRAW") && (define.second != "0")) {
            declares_overdraw_count = true;
        } else if (define.first == "ERHE_VARIANT_SDF_RAYMARCH") {
            declares_sdf_raymarch = true;
        } else if (define.first == Sdf_raymarch_interface::c_buffer_define) {
            declares_sdf_buffer = true;
        }
    }
    ERHE_VERIFY(!(declares_pvs_layered && declares_overdraw_count));
    ERHE_VERIFY(!declares_sdf_buffer || declares_sdf_raymarch);
    create_info.add_interface_block(&camera_interface.camera_block);
    if (!declares_sdf_raymarch) {
        create_info.add_interface_block(&cube_interface.cube_instance_block);
    }
    create_info.add_interface_block(&cube_interface.cube_control_block);
    if (!declares_sdf_raymarch) {
        create_info.add_interface_block(&primitive_interface.primitive_block);
    }
    create_info.add_interface_block(&joint_interface.joint_block);
    if (declares_sdf_raymarch) {
        create_info.add_interface_block(&sdf_raymarch_interface.sdf_draw_block);
        create_info.add_interface_block(&sdf_raymarch_interface.sdf_parameters_block);
        if (declares_sdf_buffer) {
            create_info.add_interface_block(&sdf_raymarch_interface.sdf_buffer_block);
        }
    } else {
        create_info.add_interface_block(&glyph_interface.glyph_block);
    }
    if (declares_pvs_layered) {
        create_info.add_interface_block(&pvs_layered_interface.pvs_layered_block);
    }
    if (declares_overdraw_count) {
        create_info.add_interface_block(&overdraw_count_block);
    }
    create_info.bind_group_layout = bind_group_layout.get();
    add_program_defines(create_info.defines);

    bool found = false;
    auto process_shader = [&create_info, &found](erhe::graphics::Shader_type shader_type, const std::filesystem::path& path) -> void
    {
        if (erhe::file::check_is_existing_non_empty_regular_file("Program_interface::make_prototype", path, true)) {
            create_info.shaders.emplace_back(shader_type, path);
            found = true;
        }
    };

    // The caller's own stages (a string source) take the place of the files.
    if (!create_info.shaders.empty()) {
        return erhe::graphics::Shader_stages_prototype{graphics_device, create_info};
    }
    for (const std::filesystem::path& shader_path : config.shader_paths) {
        const std::filesystem::path cs_path = shader_path / std::filesystem::path(create_info.name + ".comp");
        const std::filesystem::path fs_path = shader_path / std::filesystem::path(create_info.name + ".frag");
        const std::filesystem::path gs_path = shader_path / std::filesystem::path(create_info.name + ".geom");
        const std::filesystem::path vs_path = shader_path / std::filesystem::path(create_info.name + ".vert");

        process_shader(erhe::graphics::Shader_type::compute_shader,  cs_path);
        process_shader(erhe::graphics::Shader_type::fragment_shader, fs_path);
#if defined(ERHE_GRAPHICS_API_OPENGL)
        process_shader(erhe::graphics::Shader_type::geometry_shader, gs_path);
#endif
        process_shader(erhe::graphics::Shader_type::vertex_shader,   vs_path);
        if (found) {
            break;
        }
    }
    if (!found) {
        log_program_interface->error("Could not load shader source file {} (.vert / .frag / .comp / .geom)", create_info.name);
        log_program_interface->error("current directory is {}", std::filesystem::current_path().string());
        log_program_interface->flush();
        ERHE_FATAL("Missing resource file");
    }
    return erhe::graphics::Shader_stages_prototype{graphics_device, create_info};
}

auto Program_interface::make_program(erhe::graphics::Shader_stages_prototype&& prototype) -> erhe::graphics::Shader_stages
{
    ERHE_PROFILE_FUNCTION();

    if (!prototype.is_valid()) {
        log_program_interface->error("current directory is {}", std::filesystem::current_path().string());
        log_program_interface->error("Compiling shader program {} failed", prototype.name());
        return erhe::graphics::Shader_stages{graphics_device, prototype.name()};
    }

    return erhe::graphics::Shader_stages{graphics_device, std::move(prototype)};
}

} // namespace erhe::scene_renderer
