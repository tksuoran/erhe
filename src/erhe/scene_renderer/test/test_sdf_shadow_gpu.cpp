// The raymarched SDF shadow casters, VARIANT_SDF_RAYMARCH with VARIANT_DEPTH_ONLY (a 2D map) and with
// VARIANT_SHADOW_CUBE (a point cube face) (doc/erhe/shader_variants.md "SDF raymarch"), drawn by an
// IShadow_extra_casters (doc/erhe/shadows.md "Extra shadow casters"): the shadow an SDF sphere casts on the plane
// matches a mesh sphere's for a directional, a spot and a point light. Sdf_sphere_caster is the reference
// implementation of the extra casters over a raymarched function.

#include "shadow_gpu_test_fixture.hpp"

#include "erhe_scene_renderer/buffer_binding_points.hpp"
#include "erhe_scene_renderer/sdf_raymarch_interface.hpp"
#include "erhe_scene_renderer/shader_key.hpp"
#include "erhe_scene_renderer/shadow_extra_casters.hpp"

#include "erhe_graphics/buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/image_writer.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/state/depth_stencil_state.hpp"
#include "erhe_graphics/state/input_assembly_state.hpp"
#include "erhe_graphics/state/rasterization_state.hpp"
#include "erhe_log/log.hpp"
#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_sdf/sdf_glsl_emitter.hpp"
#include "gpu_test_results.hpp"

#include <fmt/format.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace erhe::scene_renderer::test {

namespace {

constexpr float c_sphere_radius = 0.25f;
const glm::vec3 c_sphere_center{0.15f, 0.6f, -0.1f};
// The head-on plane tie evidence of test_shadow_gpu.cpp: keeps the plane's own exterior lit.
constexpr float c_depth_bias_constant = -4.0f;

[[nodiscard]] auto get_log() -> const std::shared_ptr<spdlog::logger>&
{
    static const std::shared_ptr<spdlog::logger> log = []() {
        std::shared_ptr<spdlog::logger> logger = erhe::log::make_logger("erhe.scene_renderer.test.sdf_shadow");
        logger->set_level(spdlog::level::info);
        return logger;
    }();
    return log;
}

[[nodiscard]] auto repo_path(const char* relative) -> std::filesystem::path
{
    return std::filesystem::path{ERHE_SCENE_RENDERER_TEST_REPO_ROOT} / std::filesystem::path{relative};
}

using Make_buffer = std::function<std::shared_ptr<erhe::graphics::Buffer>(std::size_t byte_count, const char* debug_label)>;

// Draws one raymarched function into every shadow pass it is given. Render thread; the buffers it writes stay alive
// until clear_frame(), after the submission that reads them completed.
class Sdf_sphere_caster : public IShadow_extra_casters
{
public:
    Sdf_sphere_caster(
        erhe::graphics::Device&                               graphics_device,
        Program_interface&                                    program_interface,
        Mesh_memory&                                          mesh_memory,
        Make_buffer                                           make_buffer,
        const std::shared_ptr<const erhe::sdf::Sdf_function>& function,
        const glm::mat4&                                      world_from_local,
        const glm::vec3&                                      box_min,
        const glm::vec3&                                      box_max
    )
        : m_graphics_device  {graphics_device}
        , m_program_interface{program_interface}
        , m_mesh_memory      {mesh_memory}
        , m_make_buffer      {std::move(make_buffer)}
        , m_world_from_local {world_from_local}
        , m_box_min          {box_min}
        , m_box_max          {box_max}
        // The box is drawn by its back faces; depth clamp keeps the ones past the depth planes, and the march clips.
        , m_pipeline{
            graphics_device,
            erhe::graphics::Base_render_pipeline_create_info{
                .debug_label    = erhe::utility::Debug_label{"sdf shadow caster"},
                .input_assembly = erhe::graphics::Input_assembly_state::triangle,
                .rasterization  = graphics_device.get_info().use_depth_clamp
                    ? erhe::graphics::Rasterization_state::cull_mode_front_ccw_depth_clamp
                    : erhe::graphics::Rasterization_state::cull_mode_front_ccw,
                .depth_stencil  = erhe::graphics::Depth_stencil_state::depth_test_enabled_stencil_test_disabled(graphics_device.get_reverse_depth())
            }
        }
    {
        erhe::sdf::Sdf_glsl_emitter emitter{};
        m_program = emitter.emit(*function);
        EXPECT_TRUE(m_program.unsupported.empty()) << m_program.unsupported;
        EXPECT_FALSE(m_program.over_capacity);
        EXPECT_TRUE(m_program.buffer_entries.empty()) << "the caster binds no sdf_buffer";

        const std::size_t parameter_bytes = Sdf_raymarch_interface::parameter_slot_count * sizeof(glm::vec4);
        m_parameter_buffer = m_make_buffer(parameter_bytes, "sdf shadow caster parameters");
        std::vector<glm::vec4> parameter_slots(Sdf_raymarch_interface::parameter_slot_count, glm::vec4{0.0f});
        std::copy_n(m_program.parameter_slots.begin(), std::min(m_program.parameter_slots.size(), parameter_slots.size()), parameter_slots.begin());
        const std::span<std::byte> span = m_parameter_buffer->map_bytes(0, parameter_bytes);
        std::memcpy(span.data(), parameter_slots.data(), parameter_bytes);
        m_parameter_buffer->unmap();
    }

    auto get_serial() const -> uint64_t override
    {
        return 1;
    }

    void get_world_bounds(std::vector<erhe::math::Aabb>& out) const override
    {
        erhe::math::Aabb bounds{};
        for (int corner = 0; corner < 8; ++corner) {
            const glm::vec3 local{
                ((corner & 1) != 0) ? m_box_max.x : m_box_min.x,
                ((corner & 2) != 0) ? m_box_max.y : m_box_min.y,
                ((corner & 4) != 0) ? m_box_max.z : m_box_min.z
            };
            bounds.include(glm::vec3{m_world_from_local * glm::vec4{local, 1.0f}});
        }
        out.push_back(bounds);
    }

    auto draw(const Shadow_extra_caster_pass& pass) -> Shadow_extra_caster_result override
    {
        ++draw_count;
        erhe::graphics::Shader_stages* stages = get_stages(pass.map);
        if (stages == nullptr) {
            return Shadow_extra_caster_result::pending;
        }
        const bool front_face_flip =
            (pass.conventions.clip_space_y_flip == erhe::math::Clip_space_y_flip::enabled) !=
            (glm::determinant(glm::mat3{m_world_from_local}) < 0.0f);
        const Vertex_input_entry& empty_vertex_input = m_mesh_memory.get_empty_vertex_input();
        erhe::graphics::Render_pipeline* const pipeline = m_pipeline.get_pipeline_for(
            pass.render_pass->get_descriptor(),
            pass.color_blend,
            stages,
            empty_vertex_input.vertex_input.get(),
            &empty_vertex_input.vertex_format,
            front_face_flip,
            false,
            erhe::graphics::Indirect_count_draw_support::disabled,
            pass.color_blend_attachments
        );
        if (pipeline == nullptr) {
            return Shadow_extra_caster_result::pending;
        }

        const Sdf_raymarch_interface& sdf_interface = m_program_interface.sdf_raymarch_interface;
        const std::size_t draw_bytes = sdf_interface.sdf_draw_block.get_size_bytes();
        std::shared_ptr<erhe::graphics::Buffer> draw_buffer = m_make_buffer(draw_bytes, "sdf shadow caster draw");
        write_draw(pass, *draw_buffer, draw_bytes);
        m_frame_buffers.push_back(draw_buffer);

        const std::size_t parameter_bytes = Sdf_raymarch_interface::parameter_slot_count * sizeof(glm::vec4);
        pass.encoder.set_buffer(sdf_interface.sdf_draw_block.get_binding_target(),       draw_buffer.get(),        0, draw_bytes,      sdf_draw_buffer_binding_point);
        pass.encoder.set_buffer(sdf_interface.sdf_parameters_block.get_binding_target(), m_parameter_buffer.get(), 0, parameter_bytes, sdf_parameters_buffer_binding_point);
        pass.encoder.set_render_pipeline(*pipeline);
        pass.encoder.set_viewport_rect(pass.viewport.x, pass.viewport.y, pass.viewport.width, pass.viewport.height);
        pass.encoder.set_scissor_rect (pass.scissor.x,  pass.scissor.y,  pass.scissor.width,  pass.scissor.height);
        pass.encoder.draw_primitives(erhe::graphics::Primitive_type::triangle, 0, 36);
        return Shadow_extra_caster_result::complete;
    }

    void clear_frame()
    {
        m_frame_buffers.clear();
        draw_count = 0;
    }

    int draw_count{0};

private:
    // The caster forms of the function, one per map kind (make_sdf_raymarch_caster_key()).
    [[nodiscard]] auto get_stages(const Shadow_extra_caster_map map) -> erhe::graphics::Shader_stages*
    {
        const std::map<Shadow_extra_caster_map, std::unique_ptr<erhe::graphics::Shader_stages>>::const_iterator it = m_stages.find(map);
        if (it != m_stages.end()) {
            return it->second.get();
        }
        const Shader_key key = make_sdf_raymarch_caster_key(map);
        const std::string fragment_source = m_program.source + "\n#include \"standard.frag\"\n";
        erhe::graphics::Shader_stages_create_info create_info{
            .name             = "standard",
            .defines          = key.get_defines(),
            .define_constants = key.get_define_constants(),
            .no_vertex_input  = true,
            .shaders = {
                { erhe::graphics::Shader_type::vertex_shader,   repo_path("res/shaders/standard.vert") },
                { erhe::graphics::Shader_type::fragment_shader, std::string_view{fragment_source} }
            },
            .extra_include_paths = { repo_path("res/shaders") }
        };
        erhe::graphics::Shader_stages_prototype prototype = erhe::graphics::build_shader_stages(m_program_interface.make_prototype(std::move(create_info)));
        EXPECT_TRUE(prototype.is_valid()) << "SDF caster program failed to compile / link: " << key.describe();
        if (!prototype.is_valid()) {
            return nullptr;
        }
        std::unique_ptr<erhe::graphics::Shader_stages> stages = std::make_unique<erhe::graphics::Shader_stages>(m_graphics_device, std::move(prototype));
        erhe::graphics::Shader_stages* result = stages.get();
        m_stages.emplace(map, std::move(stages));
        return result;
    }

    // sdf_draw for one pass: the pass's projection is the camera, the light its eye.
    void write_draw(const Shadow_extra_caster_pass& pass, erhe::graphics::Buffer& buffer, const std::size_t byte_count) const
    {
        const glm::dmat4 clip_from_local = glm::dmat4{pass.clip_from_world} * glm::dmat4{m_world_from_local};
        const glm::dmat4 local_from_clip = glm::inverse(clip_from_local);
        glm::dvec4 camera_local{0.0};
        if (pass.map == Shadow_extra_caster_map::cube_face) {
            camera_local = glm::inverse(glm::dmat4{m_world_from_local}) * glm::dvec4{glm::dvec3{pass.light_position}, 1.0};
        } else if (pass.light_type == erhe::scene::Light_type::directional) {
            // The projection's depth axis: +clip z runs away from the light, toward it under reverse depth.
            const glm::dvec3 depth_axis = glm::dvec3{local_from_clip * glm::dvec4{0.0, 0.0, 1.0, 0.0}};
            camera_local = glm::dvec4{glm::normalize(pass.reverse_depth ? depth_axis : -depth_axis), 0.0};
        } else {
            // The projection centre: the point clip_from_local maps to clip x = y = w = 0.
            const glm::dvec4 eye = local_from_clip * glm::dvec4{0.0, 0.0, 1.0, 0.0};
            camera_local = glm::dvec4{glm::dvec3{eye} / eye.w, 1.0};
        }
        const glm::mat3 linear{m_world_from_local};
        const float     largest_scale = std::max(glm::length(linear[0]), std::max(glm::length(linear[1]), glm::length(linear[2])));
        const glm::mat4 normal_from_local{glm::transpose(glm::inverse(linear))};
        const glm::mat4 clip_from_local_f{clip_from_local};
        const glm::mat4 local_from_clip_f{local_from_clip};
        const glm::vec4 camera_local_f{camera_local};
        const glm::vec4 box_min_step  {m_box_min, 0.9f};
        const glm::vec4 box_max_shrink{m_box_max, 0.0f};
        const glm::vec4 depth_mode{
            (pass.depth_range == erhe::math::Depth_range::negative_one_to_one) ? 1.0f : 0.0f,
            pass.reverse_depth ? 1.0f : 0.0f,
            256.0f,
            largest_scale
        };
        const glm::vec4 caster_mode{pass.depth_clamp ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f};

        const Sdf_draw_offsets& offsets = m_program_interface.sdf_raymarch_interface.sdf_draw_offsets;
        const std::span<std::byte> span = buffer.map_bytes(0, byte_count);
        std::memset(span.data(), 0, byte_count);
        std::memcpy(span.data() + offsets.clip_from_local,   glm::value_ptr(clip_from_local_f),  sizeof(glm::mat4));
        std::memcpy(span.data() + offsets.local_from_clip,   glm::value_ptr(local_from_clip_f),  sizeof(glm::mat4));
        std::memcpy(span.data() + offsets.world_from_local,  glm::value_ptr(m_world_from_local), sizeof(glm::mat4));
        std::memcpy(span.data() + offsets.normal_from_local, glm::value_ptr(normal_from_local),  sizeof(glm::mat4));
        std::memcpy(span.data() + offsets.camera_local,      glm::value_ptr(camera_local_f),     sizeof(glm::vec4));
        std::memcpy(span.data() + offsets.box_min_step,      glm::value_ptr(box_min_step),       sizeof(glm::vec4));
        std::memcpy(span.data() + offsets.box_max_shrink,    glm::value_ptr(box_max_shrink),     sizeof(glm::vec4));
        std::memcpy(span.data() + offsets.depth_mode,        glm::value_ptr(depth_mode),         sizeof(glm::vec4));
        std::memcpy(span.data() + offsets.caster_mode,       glm::value_ptr(caster_mode),        sizeof(glm::vec4));
        buffer.unmap();
    }

    erhe::graphics::Device&                                                       m_graphics_device;
    Program_interface&                                                            m_program_interface;
    Mesh_memory&                                                                  m_mesh_memory;
    Make_buffer                                                                   m_make_buffer;
    glm::mat4                                                                     m_world_from_local;
    glm::vec3                                                                     m_box_min;
    glm::vec3                                                                     m_box_max;
    erhe::graphics::Base_render_pipeline                                          m_pipeline;
    erhe::sdf::Sdf_glsl_program                                                   m_program;
    std::shared_ptr<erhe::graphics::Buffer>                                       m_parameter_buffer;
    std::map<Shadow_extra_caster_map, std::unique_ptr<erhe::graphics::Shader_stages>> m_stages;
    std::vector<std::shared_ptr<erhe::graphics::Buffer>>                          m_frame_buffers;
};

[[nodiscard]] auto make_sphere_function(const float radius) -> std::shared_ptr<const erhe::sdf::Sdf_function>
{
    const erhe::sdf::Sdf_function_descriptor* descriptor = erhe::sdf::find_sdf_function_descriptor("sdf3d_sphere");
    EXPECT_NE(descriptor, nullptr);
    if (descriptor == nullptr) {
        return {};
    }
    erhe::sdf::Sdf_parameter_values values{*descriptor};
    values.set_value("r", erhe::sdf::Sdf_parameter_value{.float_value = radius});
    return descriptor->make(erhe::sdf::make_sdf_test_inputs(*descriptor, nullptr), values);
}

// The visibility image as an 8 bit grey PNG under the GPU test results directory; unwritten pixels red.
void write_png(const Visibility_image& image, const std::string& name)
{
    std::vector<std::byte> bytes(image.visibility.size() * 4u);
    for (std::size_t i = 0, end = image.visibility.size(); i < end; ++i) {
        const float     v = image.visibility[i];
        const glm::vec3 c = (v < 0.0f) ? glm::vec3{1.0f, 0.0f, 0.0f} : glm::vec3{glm::clamp(v, 0.0f, 1.0f)};
        for (int channel = 0; channel < 4; ++channel) {
            bytes[(i * 4u) + static_cast<std::size_t>(channel)] = static_cast<std::byte>(static_cast<uint8_t>(std::lround((channel == 3) ? 255.0f : (c[channel] * 255.0f))));
        }
    }
    const std::filesystem::path directory = erhe::graphics::test::get_results_directory();
    std::error_code error_code;
    std::filesystem::create_directories(directory, error_code);
    const std::filesystem::path path = directory / std::filesystem::path{name};
    const std::unique_ptr<erhe::graphics::Image_writer> writer = erhe::graphics::Image_writer::create();
    if (writer->write_png(path, image.size, image.size, image.size * 4, erhe::dataformat::Format::format_8_vec4_unorm, std::span<const std::byte>{bytes})) {
        get_log()->info("Sdf_shadow: wrote {}", path.string());
    }
}

} // anonymous namespace

class Sdf_shadow : public Shadow_gpu_test
{
};

class Light_case
{
public:
    Shadow_light_kind                               light_kind;
    const erhe::scene::Shadow_frustum_fit_settings* fit_settings;
    const char*                                     name;
};

// The shadow an SDF sphere casts on the plane against a mesh sphere's of the same radius (a 256 x 128 UV sphere),
// with the hard filter: the pixels whose shadowed / lit classification differs are at most 2 % of the mesh's shadow.
// The directional light also under depth clamp, its near plane the view's: the sphere lies in front of it.
TEST_F(Sdf_shadow, matches_mesh)
{
    erhe::scene::Shadow_frustum_fit_settings depth_clamp_fit{};
    depth_clamp_fit.fit_to_view_frustum    = true;
    depth_clamp_fit.fit_to_casters         = false;
    depth_clamp_fit.near_from_main_frustum = true;
    depth_clamp_fit.depth_clamp            = true;
    const std::array<Light_case, 4> light_cases{
        Light_case{Shadow_light_kind::directional, nullptr,          "directional"},
        Light_case{Shadow_light_kind::directional, &depth_clamp_fit, "directional_depth_clamp"},
        Light_case{Shadow_light_kind::spot,        nullptr,          "spot"},
        Light_case{Shadow_light_kind::point,       nullptr,          "point"}
    };

    const std::shared_ptr<const erhe::sdf::Sdf_function> function = make_sphere_function(c_sphere_radius);
    ASSERT_TRUE(function);
    const Shadow_filter_case& hard = get_shadow_filter_cases().front();
    const std::vector<Shadow_pose>& poses = get_shadow_poses();
    const Make_buffer make_buffer = [this](const std::size_t byte_count, const char* debug_label) {
        return make_host_buffer(byte_count, erhe::graphics::Buffer_usage::storage, debug_label);
    };

    for (const Light_case& light_case : light_cases) {
        const Shadow_light_kind light_kind = light_case.light_kind;
        for (std::size_t pose_index = 0; pose_index < 2; ++pose_index) {
            const Shadow_pose& pose  = poses[pose_index];
            const std::string  label = fmt::format("{}: {}", light_case.name, describe(light_kind, pose));
            SCOPED_TRACE(label);
            set_light(light_kind, pose);

            remove_casters();
            add_sphere(c_sphere_center, c_sphere_radius, 256, 128);
            render_shadow_map(Shadow_map_settings{.depth_bias_constant = c_depth_bias_constant, .fit_settings = light_case.fit_settings});
            const Visibility_image mesh_image = render_visibility(hard);

            remove_casters();
            const glm::mat4 world_from_local = get_world_from_station() * glm::translate(glm::mat4{1.0f}, c_sphere_center);
            Sdf_sphere_caster caster{
                device(), get_program_interface(), get_mesh_memory(), make_buffer, function, world_from_local,
                glm::vec3{-1.2f * c_sphere_radius}, glm::vec3{1.2f * c_sphere_radius}
            };
            render_shadow_map(Shadow_map_settings{.depth_bias_constant = c_depth_bias_constant, .fit_settings = light_case.fit_settings, .extra_casters = &caster});
            EXPECT_EQ(caster.draw_count, (light_kind == Shadow_light_kind::point) ? 6 : 1);
            const Visibility_image sdf_image = render_visibility(hard);
            caster.clear_frame();

            const std::string name = fmt::format("sdf_shadow_{}_pose{}", light_case.name, pose_index);
            write_png(mesh_image, name + "_mesh.png");
            write_png(sdf_image,  name + "_sdf.png");

            std::size_t unwritten   = 0;
            std::size_t mesh_shadow = 0;
            std::size_t sdf_shadow  = 0;
            std::size_t differing   = 0;
            for (int y = 0; y < mesh_image.size; ++y) {
                for (int x = 0; x < mesh_image.size; ++x) {
                    const float a = mesh_image.at(x, y);
                    const float b = sdf_image .at(x, y);
                    if ((a < 0.0f) || (b < 0.0f)) {
                        ++unwritten;
                        continue;
                    }
                    const bool a_shadowed = (a < 0.5f);
                    const bool b_shadowed = (b < 0.5f);
                    mesh_shadow += a_shadowed ? 1u : 0u;
                    sdf_shadow  += b_shadowed ? 1u : 0u;
                    differing   += (a_shadowed != b_shadowed) ? 1u : 0u;
                }
            }
            const double fraction = (mesh_shadow > 0) ? (static_cast<double>(differing) / static_cast<double>(mesh_shadow)) : 1.0;
            get_log()->info(
                "Sdf_shadow.matches_mesh: {}: mesh shadow {} pixels, SDF shadow {}, {} differ ({:.4f} of the mesh's shadow)",
                label, mesh_shadow, sdf_shadow, differing, fraction
            );
            EXPECT_EQ(unwritten, std::size_t{0});
            EXPECT_GT(mesh_shadow, std::size_t{1000}) << "the mesh sphere casts no shadow on the plane";
            EXPECT_LE(fraction, 0.02);
        }
    }
}

} // namespace erhe::scene_renderer::test
