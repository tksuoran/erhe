// The lit raymarched SDF, VARIANT_SDF_RAYMARCH of standard.vert / standard.frag (doc/erhe/shader_variants.md "SDF
// raymarch", doc/erhe/shader_variants.md): the lit variant of every
// descriptor's test function compiles, the marched surface shades as a mesh of the same shape and material does,
// receives a mesh's shadow, selects its material by id and fetches its textures with the placeholder coordinate and
// its ray differentials.

#include "gpu_test_fixture.hpp"
#include "gpu_test_results.hpp"
#include "scene_renderer_test_logging.hpp"

#include "erhe_scene_renderer/buffer_binding_points.hpp"
#include "erhe_scene_renderer/forward_renderer.hpp"
#include "erhe_scene_renderer/light_buffer.hpp"
#include "erhe_scene_renderer/light_set.hpp"
#include "erhe_scene_renderer/material_set.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_scene_renderer/program_interface.hpp"
#include "erhe_scene_renderer/scene_pass_resources.hpp"
#include "erhe_scene_renderer/sdf_raymarch_interface.hpp"
#include "erhe_scene_renderer/shader_key.hpp"
#include "erhe_scene_renderer/shader_variant_cache.hpp"
#include "erhe_scene_renderer/shadow_renderer.hpp"
#include "erhe_scene_renderer/generated/mesh_memory_config.hpp"

#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_graphics/buffer.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/image_writer.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/sampler.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/state/color_blend_state.hpp"
#include "erhe_graphics/state/depth_stencil_state.hpp"
#include "erhe_graphics/state/input_assembly_state.hpp"
#include "erhe_graphics/state/rasterization_state.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_log/log.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_math/viewport.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_primitive/triangle_soup.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/projection.hpp"
#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_sdf/sdf_glsl_emitter.hpp"

#include <fmt/format.h>
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace erhe::scene_renderer::test {

static_assert(Sdf_raymarch_interface::parameter_slot_count == erhe::sdf::sdf_glsl_parameter_capacity);

namespace {

using erhe::graphics::test::Gpu_test;
using erhe::primitive::Material;

constexpr int c_view_size = 256;

// The measured numbers at info, on a logger of the test's own (logs/log.txt and the console).
[[nodiscard]] auto get_log() -> const std::shared_ptr<spdlog::logger>&
{
    static const std::shared_ptr<spdlog::logger> log = []() {
        std::shared_ptr<spdlog::logger> logger = erhe::log::make_logger("erhe.scene_renderer.test.sdf_lit");
        logger->set_level(spdlog::level::info);
        return logger;
    }();
    return log;
}

[[nodiscard]] auto repo_path(const char* relative) -> std::filesystem::path
{
    return std::filesystem::path{ERHE_SCENE_RENDERER_TEST_REPO_ROOT} / std::filesystem::path{relative};
}

class Box_face
{
public:
    glm::vec3 normal;
    glm::vec3 corners[4]; // counter-clockwise seen from outside
};

// The placeholder coordinate (erhe_sdf_raymarch_texcoord()): the two coordinates other than the face axis.
[[nodiscard]] auto placeholder_texcoord(const glm::vec3& p, const glm::vec3& normal) -> glm::vec2
{
    if (normal.x != 0.0f) {
        return glm::vec2{p.y, p.z};
    }
    if (normal.y != 0.0f) {
        return glm::vec2{p.x, p.z};
    }
    return glm::vec2{p.x, p.y};
}

// The function of a descriptor with its test inputs and the given float parameters over the defaults.
[[nodiscard]] auto make_function(
    const char*                                         name,
    const std::vector<std::pair<const char*, float>>&   floats,
    const std::vector<std::pair<const char*, int>>&     ints = {}
) -> std::shared_ptr<const erhe::sdf::Sdf_function>
{
    const erhe::sdf::Sdf_function_descriptor* descriptor = erhe::sdf::find_sdf_function_descriptor(name);
    EXPECT_NE(descriptor, nullptr) << name;
    if (descriptor == nullptr) {
        return {};
    }
    erhe::sdf::Sdf_parameter_values values{*descriptor};
    for (const std::pair<const char*, float>& value : floats) {
        values.set_value(value.first, erhe::sdf::Sdf_parameter_value{.float_value = value.second});
    }
    for (const std::pair<const char*, int>& value : ints) {
        values.set_value(value.first, erhe::sdf::Sdf_parameter_value{.int_value = value.second});
    }
    return descriptor->make(erhe::sdf::make_sdf_test_inputs(*descriptor, nullptr), values);
}

// A sphere whose radius is read from sdf_buffer, the cheapest function with buffer data.
class Buffer_sphere_function : public erhe::sdf::Sdf_function
{
public:
    explicit Buffer_sphere_function(const float radius)
        : m_data{erhe::sdf::make_sdf_glsl_buffer_data(std::vector<std::uint32_t>{std::bit_cast<std::uint32_t>(radius), 0u, 0u, 0u})}
        , m_radius{radius}
    {
    }

    void evaluate(std::span<const glm::vec3> positions, std::span<float> distances, std::span<float> ids, erhe::sdf::Sdf_scratch&) const override
    {
        for (std::size_t i = 0; i < positions.size(); ++i) {
            distances[i] = glm::length(positions[i]) - m_radius;
        }
        std::fill(ids.begin(), ids.end(), 0.0f);
    }
    void get_lipschitz(std::span<const glm::vec3>, std::span<const float>, std::span<float> bounds, erhe::sdf::Sdf_scratch&) const override
    {
        std::fill(bounds.begin(), bounds.end(), 1.0f);
    }
    auto get_bounds() const -> erhe::math::Aabb override { return erhe::math::Aabb{.min = glm::vec3{-m_radius}, .max = glm::vec3{m_radius}}; }
    auto is_exact  () const -> bool override { return true; }
    void emit_glsl(erhe::sdf::Sdf_glsl_emitter& emitter) const override
    {
        const std::string byte_offset = emitter.add_buffer_data(m_data);
        emitter.set_body(
            "    float radius = uintBitsToFloat(sdf_buffer.words[uint(" + byte_offset + ") >> 2]);\n"
            "    return vec2(length(p) - radius, 0.0);\n"
        );
    }

private:
    std::shared_ptr<const erhe::sdf::Sdf_glsl_buffer_data> m_data;
    float                                                  m_radius;
};

} // anonymous namespace

// One lit SDF draw: the function, its node transform, its march box (local) and the material of each id.
class Sdf_lit_draw
{
public:
    std::shared_ptr<const erhe::sdf::Sdf_function> function;
    glm::mat4                                      world_from_local{1.0f};
    glm::vec3                                      box_min{-1.0f};
    glm::vec3                                      box_max{ 1.0f};
    float                                          step_scale{0.9f};
    int                                            max_steps {256};
    std::array<const Material*, 8>                 materials{};
};

// One rendered view: linear color (r < 0 where nothing was drawn) and the depth buffer.
class Lit_image
{
public:
    std::vector<glm::vec4> color;
    std::vector<float>     depth;
    int                    size{0};

    [[nodiscard]] auto at      (const int x, const int y) const -> const glm::vec4& { return color[(static_cast<std::size_t>(y) * static_cast<std::size_t>(size)) + static_cast<std::size_t>(x)]; }
    [[nodiscard]] auto depth_at(const int x, const int y) const -> float            { return depth[(static_cast<std::size_t>(y) * static_cast<std::size_t>(size)) + static_cast<std::size_t>(x)]; }
    [[nodiscard]] auto covered (const int x, const int y) const -> bool             { return at(x, y).r >= 0.0f; }

    // Covered, and every pixel within `margin` pixels is covered too.
    [[nodiscard]] auto inside(const int x, const int y, const int margin) const -> bool
    {
        for (int dy = -margin; dy <= margin; ++dy) {
            for (int dx = -margin; dx <= margin; ++dx) {
                const int sx = x + dx;
                const int sy = y + dy;
                if ((sx < 0) || (sy < 0) || (sx >= size) || (sy >= size) || !covered(sx, sy)) {
                    return false;
                }
            }
        }
        return true;
    }
};

class Sdf_lit : public Gpu_test
{
protected:
    void SetUp() override
    {
        Gpu_test::SetUp();
        initialize_scene_renderer_test_logging();

        erhe::graphics::Device& graphics_device = device();
        m_mesh_memory = std::make_unique<Mesh_memory>(m_mesh_memory_config, graphics_device);
        m_program_interface_config.shader_paths = { repo_path("res/shaders") };
        m_program_interface    = std::make_unique<Program_interface>(graphics_device, *m_mesh_memory, m_program_interface_config);
        m_shader_variant_cache = std::make_unique<Shader_variant_cache>(graphics_device, *m_program_interface);
        m_fallback_sampler     = std::make_unique<erhe::graphics::Sampler>(
            graphics_device,
            erhe::graphics::Sampler_create_info{.debug_label = "sdf lit test fallback sampler"}
        );
        submit_and_wait(
            [&](erhe::graphics::Command_buffer& command_buffer) {
                m_fallback_texture = graphics_device.create_dummy_texture(command_buffer, erhe::dataformat::Format::format_8_vec4_srgb);
                m_material_set = std::make_unique<Material_set>(
                    Material_set_create_info{
                        .graphics_device        = &graphics_device,
                        .material_interface     = &m_program_interface->material_interface,
                        .bind_group_layout      = m_program_interface->bind_group_layout.get(),
                        .fallback_texture       = m_fallback_texture.get(),
                        .fallback_sampler       = m_fallback_sampler.get(),
                        .max_textures           = 16,
                        .initial_material_count = 8,
                        .debug_label            = erhe::utility::Debug_label{"sdf lit test material set"}
                    }
                );
                m_pass_resources   = std::make_unique<Scene_pass_resources>(graphics_device, command_buffer, *m_program_interface, nullptr, *m_material_set);
                m_forward_renderer = std::make_unique<Forward_renderer>(graphics_device, *m_mesh_memory, *m_program_interface, *m_shader_variant_cache, *m_pass_resources);
                m_shadow_renderer  = std::make_unique<Shadow_renderer>(graphics_device, command_buffer, *m_mesh_memory, *m_program_interface, *m_shader_variant_cache);
            }
        );

        const bool reverse_depth = graphics_device.get_reverse_depth();
        const bool y_flip        = graphics_device.get_info().coordinate_conventions.clip_space_y_flip == erhe::math::Clip_space_y_flip::enabled;
        m_mesh_pipeline = std::make_unique<erhe::graphics::Base_render_pipeline>(
            graphics_device,
            erhe::graphics::Base_render_pipeline_create_info{
                .debug_label    = erhe::utility::Debug_label{"sdf lit test mesh"},
                .input_assembly = erhe::graphics::Input_assembly_state::triangle,
                .rasterization  = erhe::graphics::Rasterization_state::cull_mode_back_ccw.with_winding_flip_if(y_flip),
                .depth_stencil  = erhe::graphics::Depth_stencil_state::depth_test_enabled_stencil_test_disabled(reverse_depth)
            }
        );
        // As the editor's viewport form: back faces of the box, the fragment writes the hit depth.
        const erhe::graphics::Rasterization_state& sdf_rasterization = graphics_device.get_info().use_depth_clamp
            ? erhe::graphics::Rasterization_state::cull_mode_front_ccw_depth_clamp
            : erhe::graphics::Rasterization_state::cull_mode_front_ccw;
        m_sdf_pipeline = std::make_unique<erhe::graphics::Base_render_pipeline>(
            graphics_device,
            erhe::graphics::Base_render_pipeline_create_info{
                .debug_label    = erhe::utility::Debug_label{"sdf lit test sdf"},
                .input_assembly = erhe::graphics::Input_assembly_state::triangle,
                .rasterization  = sdf_rasterization.with_winding_flip_if(y_flip),
                .depth_stencil  = erhe::graphics::Depth_stencil_state::depth_test_enabled_stencil_test_disabled(reverse_depth)
            }
        );

        m_camera = std::make_shared<erhe::scene::Camera>("sdf lit test camera");
        set_perspective_camera(glm::vec3{0.0f, 0.0f, 2.5f}, glm::vec3{0.0f}, glm::vec3{0.0f, 1.0f, 0.0f});
    }

    void TearDown() override
    {
        device().wait_idle();
        m_light_projections.clear();
        m_light_projections.shadow_map_texture.reset();
        m_shadow_render_passes.clear();
        m_shadow_map.reset();
        m_lights.clear();
        m_camera.reset();
        m_sdf_stages.clear();
        m_sdf_pipeline.reset();
        m_mesh_pipeline.reset();
        m_materials.clear();
        m_textures.clear();
        m_shadow_renderer.reset();
        m_forward_renderer.reset();
        m_pass_resources.reset();
        m_material_set.reset();
        m_fallback_sampler.reset();
        m_fallback_texture.reset();
        m_shader_variant_cache.reset();
        m_program_interface.reset();
        m_mesh_memory.reset();
        Gpu_test::TearDown();
    }

    [[nodiscard]] auto make_material(const erhe::primitive::Material_create_info& create_info) -> std::shared_ptr<Material>
    {
        std::shared_ptr<Material> material = std::make_shared<Material>(create_info);
        m_materials.push_back(material);
        m_material_set->sync_library(std::span<const std::shared_ptr<Material>>{m_materials});
        return material;
    }

    // RGBA8 unorm texture whose level i is texels(i, x, y), filled level by level.
    template <typename Texel_function>
    [[nodiscard]] auto make_texture(const int size, const int level_count, Texel_function texel, const char* debug_label) -> std::shared_ptr<erhe::graphics::Texture>
    {
        std::shared_ptr<erhe::graphics::Texture> texture = std::make_shared<erhe::graphics::Texture>(
            device(),
            erhe::graphics::Texture_create_info{
                .device      = device(),
                .usage_mask  =
                    erhe::graphics::Image_usage_flag_bit_mask::sampled |
                    erhe::graphics::Image_usage_flag_bit_mask::transfer_dst,
                .type        = erhe::graphics::Texture_type::texture_2d,
                .pixelformat = erhe::dataformat::Format::format_8_vec4_unorm,
                .width       = size,
                .height      = size,
                .level_count = level_count,
                .debug_label = erhe::utility::Debug_label{debug_label}
            }
        );
        for (int level = 0; level < level_count; ++level) {
            const int level_size = std::max(size >> level, 1);
            std::vector<uint8_t> texels(static_cast<std::size_t>(level_size) * static_cast<std::size_t>(level_size) * 4u);
            for (int y = 0; y < level_size; ++y) {
                for (int x = 0; x < level_size; ++x) {
                    const glm::u8vec4 value = texel(level, level_size, x, y);
                    const std::size_t i     = ((static_cast<std::size_t>(y) * static_cast<std::size_t>(level_size)) + static_cast<std::size_t>(x)) * 4u;
                    texels[i + 0] = value.r;
                    texels[i + 1] = value.g;
                    texels[i + 2] = value.b;
                    texels[i + 3] = value.a;
                }
            }
            seed_subresource_rgba8(*texture, 0, static_cast<unsigned int>(level), std::span<const uint8_t>{texels});
        }
        m_textures.push_back(texture);
        return texture;
    }

    void set_perspective_camera(const glm::vec3& eye, const glm::vec3& target, const glm::vec3& up)
    {
        erhe::scene::Projection projection{};
        projection.projection_type    = erhe::scene::Projection::Type::perspective_vertical;
        projection.perspective_z_near = 0.5f;
        projection.perspective_z_far  = 20.0f;
        projection.fov_y              = glm::radians(40.0f);
        m_camera->set_projection(projection);
        m_camera->set_world_from_node(erhe::math::create_look_at(eye, target, up));
    }

    void set_orthographic_camera(const glm::vec3& eye, const glm::vec3& target, const glm::vec3& up, const float extent, const float z_near, const float z_far)
    {
        m_camera->set_projection(
            erhe::scene::Projection{
                .projection_type     = erhe::scene::Projection::Type::orthographic,
                .orthographic_z_near = z_near,
                .orthographic_z_far  = z_far,
                .ortho_width         = 2.0f * extent,
                .ortho_height        = 2.0f * extent
            }
        );
        m_camera->set_world_from_node(erhe::math::create_look_at(eye, target, up));
    }

    [[nodiscard]] static auto make_light(
        const erhe::scene::Light_type type,
        const glm::vec3&              position,
        const glm::vec3&              target,
        const float                   intensity,
        const bool                    cast_shadow
    ) -> std::shared_ptr<erhe::scene::Light>
    {
        std::shared_ptr<erhe::scene::Light> light = std::make_shared<erhe::scene::Light>("sdf lit test light");
        light->set_light_type (type);
        light->set_color      (glm::vec3{1.0f, 1.0f, 1.0f});
        light->set_intensity  (intensity);
        light->set_range      (20.0f);
        light->set_cast_shadow(cast_shadow);
        // Node +Z points toward the light.
        const glm::vec3 up = (std::abs(glm::normalize(position - target).y) > 0.9f) ? glm::vec3{0.0f, 0.0f, -1.0f} : glm::vec3{0.0f, 1.0f, 0.0f};
        light->set_world_from_node(erhe::math::create_look_at(position, target, up));
        return light;
    }

    // Resolves the lights; without shadow-mapped lights the projections are applied here, with them by the shadow pass.
    void set_lights(const std::vector<std::shared_ptr<erhe::scene::Light>>& lights, const Light_count_limits& limits)
    {
        m_lights = lights;
        m_light_set.invalidate();
        m_light_set.resolve(std::span<const std::shared_ptr<erhe::scene::Light>>{m_lights}, limits, m_program_interface->light_interface.max_light_count);
        erhe::graphics::Device& graphics_device = device();
        const erhe::math::Coordinate_conventions conventions = graphics_device.get_info().coordinate_conventions;
        const erhe::scene::Camera_snapshot camera_snapshot{*m_camera};
        const erhe::math::Viewport viewport{0, 0, c_view_size, c_view_size};
        m_light_projections.apply(
            m_light_set,
            &camera_snapshot,
            viewport,
            viewport,
            nullptr,
            graphics_device.get_reverse_depth(),
            conventions.native_depth_range,
            conventions
        );
        m_shadow_map_format = erhe::dataformat::Format::format_undefined;
    }

    // Renders the 2D shadow map of the resolved lights with the shadow casting meshes of `casters`.
    void render_shadow_map(const std::vector<std::shared_ptr<erhe::scene::Mesh>>& casters)
    {
        erhe::graphics::Device& graphics_device = device();
        const bool reverse_depth = graphics_device.get_reverse_depth();
        constexpr int resolution = 1024;
        m_shadow_render_passes.clear();
        m_shadow_map_format = erhe::dataformat::Format::format_d32_sfloat;
        m_shadow_map = std::make_shared<erhe::graphics::Texture>(
            graphics_device,
            erhe::graphics::Texture_create_info{
                .device            = graphics_device,
                .usage_mask        =
                    erhe::graphics::Image_usage_flag_bit_mask::depth_stencil_attachment |
                    erhe::graphics::Image_usage_flag_bit_mask::sampled |
                    erhe::graphics::Image_usage_flag_bit_mask::transfer_dst,
                .type              = erhe::graphics::Texture_type::texture_2d_array,
                .pixelformat       = m_shadow_map_format,
                .width             = resolution,
                .height            = resolution,
                .depth             = 1,
                .array_layer_count = 1,
                .debug_label       = erhe::utility::Debug_label{"sdf lit test shadow map"}
            }
        );
        submit_and_wait(
            [&](erhe::graphics::Command_buffer& command_buffer) {
                command_buffer.transition_texture_layout(*m_shadow_map, erhe::graphics::Image_layout::depth_stencil_read_only_optimal);
            }
        );
        constexpr uint64_t shadow_map_sampled =
            erhe::graphics::Image_usage_flag_bit_mask::sampled |
            erhe::graphics::Image_usage_flag_bit_mask::fragment_shader;
        erhe::graphics::Render_pass_descriptor descriptor{};
        descriptor.depth_attachment.texture        = m_shadow_map.get();
        descriptor.depth_attachment.texture_level  = 0;
        descriptor.depth_attachment.texture_layer  = 0;
        descriptor.depth_attachment.load_action    = erhe::graphics::Load_action::Clear;
        descriptor.depth_attachment.store_action   = erhe::graphics::Store_action::Store;
        descriptor.depth_attachment.usage_before   = shadow_map_sampled;
        descriptor.depth_attachment.layout_before  = erhe::graphics::Image_layout::depth_stencil_read_only_optimal;
        descriptor.depth_attachment.usage_after    = shadow_map_sampled;
        descriptor.depth_attachment.layout_after   = erhe::graphics::Image_layout::depth_stencil_read_only_optimal;
        descriptor.depth_attachment.clear_value[0] = reverse_depth ? 0.0 : 1.0;
        descriptor.render_target_width             = resolution;
        descriptor.render_target_height            = resolution;
        descriptor.debug_label                     = erhe::utility::Debug_label{"sdf lit test shadow pass"};
        m_shadow_render_passes.push_back(std::make_unique<erhe::graphics::Render_pass>(graphics_device, descriptor));

        const erhe::math::Coordinate_conventions conventions = graphics_device.get_info().coordinate_conventions;
        const erhe::math::Viewport view_viewport  {0, 0, c_view_size, c_view_size};
        const erhe::math::Viewport shadow_viewport{0, 0, resolution, resolution};
        const std::span<const std::shared_ptr<erhe::scene::Mesh>> meshes{casters};
        const std::span<const Joint_pose> no_joint_poses{};
        const erhe::scene::Camera_snapshot camera_snapshot{*m_camera};
        submit_and_wait(
            [&](erhe::graphics::Command_buffer& command_buffer) {
                m_material_set->update(command_buffer);
                const bool rendered = m_shadow_renderer->render(
                    Shadow_renderer::Render_parameters{
                        .command_buffer        = command_buffer,
                        .view_camera           = &camera_snapshot,
                        .view_camera_viewport  = view_viewport,
                        .light_camera_viewport = shadow_viewport,
                        .texture               = m_shadow_map,
                        .render_passes         = m_shadow_render_passes,
                        .mesh_spans            = { meshes },
                        .light_set             = m_light_set,
                        .joint_poses           = no_joint_poses,
                        .material_source       = m_material_set.get(),
                        .light_projections     = m_light_projections,
                        .reverse_depth         = reverse_depth,
                        .depth_range           = conventions.native_depth_range,
                        .conventions           = conventions,
                        .fit_settings          = nullptr,
                        .depth_bias_constant   = 0.0f,
                        .depth_bias_slope      = 0.0f,
                        .cull_mode             = Shadow_cull_mode::cull_back
                    }
                );
                static_cast<void>(rendered);
            }
        );
    }

    [[nodiscard]] auto make_mesh(
        const char*                                      name,
        const erhe::primitive::Triangle_soup&            soup,
        const std::shared_ptr<Material>&                 material,
        const bool                                       cast_shadow
    ) -> std::shared_ptr<erhe::scene::Mesh>
    {
        std::optional<erhe::primitive::Buffer_mesh> buffer_mesh = erhe::primitive::build_buffer_mesh_from_triangle_soup(
            soup,
            m_mesh_memory->make_primitive_buffer_info()
        );
        EXPECT_TRUE(buffer_mesh.has_value()) << name << " mesh build failed";
        if (!buffer_mesh.has_value()) {
            return {};
        }
        std::shared_ptr<erhe::scene::Mesh> mesh = std::make_shared<erhe::scene::Mesh>(name);
        mesh->add_primitive(std::make_shared<erhe::primitive::Primitive>(std::move(buffer_mesh.value())), material);
        mesh->set_value(erhe::scene::Mesh::shadow_cast_property, cast_shadow);
        submit_and_wait(
            [&](erhe::graphics::Command_buffer& command_buffer) {
                m_mesh_memory->flush(command_buffer);
            }
        );
        return mesh;
    }

    // A UV sphere at the origin; the normals are exact.
    [[nodiscard]] auto make_sphere_mesh(const float radius, const std::shared_ptr<Material>& material) -> std::shared_ptr<erhe::scene::Mesh>
    {
        constexpr int stacks = 128;
        constexpr int slices = 256;
        erhe::primitive::Triangle_soup soup{};
        soup.vertex_format = erhe::dataformat::Vertex_format{
            erhe::dataformat::Vertex_stream{
                0,
                {
                    {erhe::dataformat::Format::format_32_vec3_float, erhe::dataformat::Vertex_attribute_usage::position, 0},
                    {erhe::dataformat::Format::format_32_vec3_float, erhe::dataformat::Vertex_attribute_usage::normal,   0},
                    // White: the standard shader multiplies the base color by it.
                    {erhe::dataformat::Format::format_32_vec4_float, erhe::dataformat::Vertex_attribute_usage::color,    0}
                }
            }
        };
        for (int i = 0; i <= stacks; ++i) {
            const float theta = glm::pi<float>() * static_cast<float>(i) / static_cast<float>(stacks);
            for (int j = 0; j <= slices; ++j) {
                const float     phi    = glm::two_pi<float>() * static_cast<float>(j) / static_cast<float>(slices);
                const glm::vec3 normal{std::sin(theta) * std::cos(phi), std::cos(theta), std::sin(theta) * std::sin(phi)};
                const glm::vec3 position = radius * normal;
                const float vertex[10] = { position.x, position.y, position.z, normal.x, normal.y, normal.z, 1.0f, 1.0f, 1.0f, 1.0f };
                const std::size_t offset = soup.vertex_data.size();
                soup.vertex_data.resize(offset + sizeof(vertex));
                std::memcpy(soup.vertex_data.data() + offset, vertex, sizeof(vertex));
            }
        }
        for (int i = 0; i < stacks; ++i) {
            for (int j = 0; j < slices; ++j) {
                const uint32_t a = static_cast<uint32_t>((i * (slices + 1)) + j);
                const uint32_t b = static_cast<uint32_t>(((i + 1) * (slices + 1)) + j);
                const uint32_t c = b + 1u;
                const uint32_t d = a + 1u;
                for (const uint32_t index : { a, c, b, a, d, c }) {
                    soup.index_data.push_back(index);
                }
            }
        }
        return make_mesh("sphere", soup, material, false);
    }

    // An axis aligned box with the placeholder texture coordinate on each face.
    [[nodiscard]] auto make_box_mesh(const glm::vec3& a, const glm::vec3& b, const std::shared_ptr<Material>& material, const bool cast_shadow) -> std::shared_ptr<erhe::scene::Mesh>
    {
        const std::array<Box_face, 6> faces{
            Box_face{.normal = { 0.0f,  1.0f,  0.0f}, .corners = {{a.x, b.y, a.z}, {a.x, b.y, b.z}, {b.x, b.y, b.z}, {b.x, b.y, a.z}}},
            Box_face{.normal = { 0.0f, -1.0f,  0.0f}, .corners = {{a.x, a.y, a.z}, {b.x, a.y, a.z}, {b.x, a.y, b.z}, {a.x, a.y, b.z}}},
            Box_face{.normal = { 1.0f,  0.0f,  0.0f}, .corners = {{b.x, a.y, a.z}, {b.x, b.y, a.z}, {b.x, b.y, b.z}, {b.x, a.y, b.z}}},
            Box_face{.normal = {-1.0f,  0.0f,  0.0f}, .corners = {{a.x, a.y, a.z}, {a.x, a.y, b.z}, {a.x, b.y, b.z}, {a.x, b.y, a.z}}},
            Box_face{.normal = { 0.0f,  0.0f,  1.0f}, .corners = {{a.x, a.y, b.z}, {b.x, a.y, b.z}, {b.x, b.y, b.z}, {a.x, b.y, b.z}}},
            Box_face{.normal = { 0.0f,  0.0f, -1.0f}, .corners = {{a.x, a.y, a.z}, {a.x, b.y, a.z}, {b.x, b.y, a.z}, {b.x, a.y, a.z}}}
        };
        erhe::primitive::Triangle_soup soup{};
        soup.vertex_format = erhe::dataformat::Vertex_format{
            erhe::dataformat::Vertex_stream{
                0,
                {
                    {erhe::dataformat::Format::format_32_vec3_float, erhe::dataformat::Vertex_attribute_usage::position,  0},
                    {erhe::dataformat::Format::format_32_vec3_float, erhe::dataformat::Vertex_attribute_usage::normal,    0},
                    {erhe::dataformat::Format::format_32_vec2_float, erhe::dataformat::Vertex_attribute_usage::tex_coord, 0},
                    {erhe::dataformat::Format::format_32_vec4_float, erhe::dataformat::Vertex_attribute_usage::color,     0}
                }
            }
        };
        for (const Box_face& face : faces) {
            const uint32_t base = static_cast<uint32_t>(soup.vertex_data.size() / (12 * sizeof(float)));
            for (const glm::vec3& corner : face.corners) {
                const glm::vec2 texcoord = placeholder_texcoord(corner, face.normal);
                const float vertex[12] = { corner.x, corner.y, corner.z, face.normal.x, face.normal.y, face.normal.z, texcoord.x, texcoord.y, 1.0f, 1.0f, 1.0f, 1.0f };
                const std::size_t offset = soup.vertex_data.size();
                soup.vertex_data.resize(offset + sizeof(vertex));
                std::memcpy(soup.vertex_data.data() + offset, vertex, sizeof(vertex));
            }
            for (const uint32_t index : { 0u, 1u, 2u, 0u, 2u, 3u }) {
                soup.index_data.push_back(base + index);
            }
        }
        return make_mesh("box", soup, material, cast_shadow);
    }

    // The lit program of a function and a key, built once per (source, key).
    [[nodiscard]] auto get_sdf_stages(const erhe::sdf::Sdf_glsl_program& program, const Shader_key& key) -> erhe::graphics::Shader_stages*
    {
        const std::string cache_key = fmt::format("{:016x} {:016x}", program.source_hash, key.get_hash());
        const auto it = m_sdf_stages.find(cache_key);
        if (it != m_sdf_stages.end()) {
            return it->second.get();
        }
        erhe::graphics::Shader_stages_prototype prototype = build_sdf_prototype(program, key);
        EXPECT_TRUE(prototype.is_valid()) << "lit SDF program failed to compile / link";
        if (!prototype.is_valid()) {
            return nullptr;
        }
        std::unique_ptr<erhe::graphics::Shader_stages> stages = std::make_unique<erhe::graphics::Shader_stages>(device(), std::move(prototype));
        erhe::graphics::Shader_stages* result = stages.get();
        m_sdf_stages.emplace(cache_key, std::move(stages));
        return result;
    }

    // The fragment stage is the emitted source, then standard.frag.
    [[nodiscard]] auto build_sdf_prototype(const erhe::sdf::Sdf_glsl_program& program, const Shader_key& key) -> erhe::graphics::Shader_stages_prototype
    {
        std::vector<std::pair<std::string, std::string>> defines = key.get_defines();
        if (!program.buffer_entries.empty()) {
            defines.emplace_back(Sdf_raymarch_interface::c_buffer_define, "1");
        }
        const std::string fragment_source = program.source + "\n#include \"standard.frag\"\n";
        erhe::graphics::Shader_stages_create_info create_info{
            .name             = "standard",
            .defines          = defines,
            .define_constants = key.get_define_constants(),
            .no_vertex_input  = true,
            .shaders = {
                { erhe::graphics::Shader_type::vertex_shader,   repo_path("res/shaders/standard.vert") },
                { erhe::graphics::Shader_type::fragment_shader, std::string_view{fragment_source} }
            },
            .extra_include_paths = { repo_path("res/shaders") }
        };
        return erhe::graphics::build_shader_stages(m_program_interface->make_prototype(std::move(create_info)));
    }

    // The environment key the mesh draws of the test passes have (one function).
    [[nodiscard]] auto get_environment_key() const -> Shader_key
    {
        return make_environment_key(
            Color_pass_environment{
                .light_partition        = m_light_projections.light_partition,
                .shadow_filter          = 0,
                .shadow_bias            = 1,
                .shadow_technique       = 0,
                .shadow_depth_bits      = get_shadow_depth_bits_axis(m_shadow_map_format),
                .specular_anti_aliasing = Specular_anti_aliasing::off
            }
        );
    }

    // Draws `draw` into the open render pass: the pass prologue, the variant's blocks, 36 vertices.
    void draw_sdf(
        erhe::graphics::Command_buffer&         command_buffer,
        erhe::graphics::Render_command_encoder& encoder,
        const erhe::graphics::Render_pass&      render_pass,
        const Base_render_parameters&           base,
        const Sdf_lit_draw&                     draw,
        std::vector<std::shared_ptr<erhe::graphics::Buffer>>& keep_alive
    )
    {
        static_cast<void>(command_buffer);
        erhe::sdf::Sdf_glsl_emitter emitter{};
        const erhe::sdf::Sdf_glsl_program program = emitter.emit(*draw.function);
        EXPECT_TRUE(program.unsupported.empty()) << program.unsupported;
        if (!program.unsupported.empty()) {
            return;
        }
        std::vector<const Material*> materials;
        for (const Material* material : draw.materials) {
            materials.push_back(material);
        }
        const Shader_key key = make_sdf_raymarch_key(get_environment_key(), std::span<const Material* const>{materials});
        erhe::graphics::Shader_stages* stages = get_sdf_stages(program, key);
        if (stages == nullptr) {
            return;
        }

        erhe::graphics::Device& graphics_device = device();
        const erhe::math::Coordinate_conventions conventions = graphics_device.get_info().coordinate_conventions;
        const erhe::scene::Camera_snapshot& camera = *base.views.front().camera;
        const erhe::scene::Camera_projection_transforms transforms = camera.projection_transforms(base.viewport, base.reverse_depth, base.depth_range, conventions);
        const glm::mat4 clip_from_local = transforms.clip_from_world.get_matrix() * draw.world_from_local;
        const glm::vec4 camera_world    = camera.projection().is_orthographic()
            ? (camera.world_from_node() * glm::vec4{0.0f, 0.0f, 1.0f, 0.0f})
            : camera.position_in_world();
        const glm::mat3 linear{draw.world_from_local};
        const float     largest_scale = std::max(glm::length(linear[0]), std::max(glm::length(linear[1]), glm::length(linear[2])));
        const glm::mat4 normal_from_local{glm::transpose(glm::inverse(linear))};
        const glm::vec4 camera_local = glm::inverse(draw.world_from_local) * camera_world;
        const glm::vec4 box_min_step  {draw.box_min, draw.step_scale};
        const glm::vec4 box_max_shrink{draw.box_max, 0.0f};
        const glm::vec4 depth_mode{
            (base.depth_range == erhe::math::Depth_range::negative_one_to_one) ? 1.0f : 0.0f,
            base.reverse_depth ? 1.0f : 0.0f,
            static_cast<float>(draw.max_steps),
            largest_scale
        };
        std::array<uint32_t, 8> slots{};
        for (std::size_t i = 0; i < 8; ++i) {
            const Material* material = (draw.materials[i] != nullptr) ? draw.materials[i] : draw.materials[0];
            const std::optional<uint32_t> slot = m_material_set->get_slot(material);
            EXPECT_TRUE(slot.has_value());
            slots[i] = slot.value_or(Material_set::default_material_slot_index);
        }

        const Sdf_raymarch_interface& sdf_interface = m_program_interface->sdf_raymarch_interface;
        const Sdf_draw_offsets&       offsets       = sdf_interface.sdf_draw_offsets;
        const std::size_t draw_bytes      = sdf_interface.sdf_draw_block.get_size_bytes();
        const std::size_t parameter_bytes = Sdf_raymarch_interface::parameter_slot_count * sizeof(glm::vec4);
        std::shared_ptr<erhe::graphics::Buffer> draw_buffer      = make_host_buffer(draw_bytes,      erhe::graphics::Buffer_usage::storage, "sdf lit test draw");
        std::shared_ptr<erhe::graphics::Buffer> parameter_buffer = make_host_buffer(parameter_bytes, erhe::graphics::Buffer_usage::storage, "sdf lit test parameters");
        {
            const glm::mat4 local_from_clip = glm::inverse(clip_from_local);
            const std::span<std::byte> span = draw_buffer->map_bytes(0, draw_bytes);
            std::memset(span.data(), 0, draw_bytes);
            std::memcpy(span.data() + offsets.clip_from_local,   glm::value_ptr(clip_from_local),   sizeof(glm::mat4));
            std::memcpy(span.data() + offsets.local_from_clip,   glm::value_ptr(local_from_clip),   sizeof(glm::mat4));
            std::memcpy(span.data() + offsets.world_from_local,  glm::value_ptr(draw.world_from_local), sizeof(glm::mat4));
            std::memcpy(span.data() + offsets.normal_from_local, glm::value_ptr(normal_from_local), sizeof(glm::mat4));
            std::memcpy(span.data() + offsets.camera_local,      glm::value_ptr(camera_local),      sizeof(glm::vec4));
            std::memcpy(span.data() + offsets.box_min_step,      glm::value_ptr(box_min_step),      sizeof(glm::vec4));
            std::memcpy(span.data() + offsets.box_max_shrink,    glm::value_ptr(box_max_shrink),    sizeof(glm::vec4));
            std::memcpy(span.data() + offsets.depth_mode,        glm::value_ptr(depth_mode),        sizeof(glm::vec4));
            std::memcpy(span.data() + offsets.material_slots,    slots.data(),                      sizeof(slots));
            draw_buffer->unmap();
        }
        {
            std::vector<glm::vec4> parameter_slots(Sdf_raymarch_interface::parameter_slot_count, glm::vec4{0.0f});
            EXPECT_FALSE(program.over_capacity);
            std::copy_n(program.parameter_slots.begin(), std::min(program.parameter_slots.size(), parameter_slots.size()), parameter_slots.begin());
            const std::span<std::byte> span = parameter_buffer->map_bytes(0, parameter_bytes);
            std::memcpy(span.data(), parameter_slots.data(), parameter_bytes);
            parameter_buffer->unmap();
        }
        keep_alive.push_back(draw_buffer);
        keep_alive.push_back(parameter_buffer);
        std::shared_ptr<erhe::graphics::Buffer> data_buffer{};
        std::size_t                             data_bytes = 0;
        if (!program.buffer_entries.empty()) {
            EXPECT_FALSE(program.over_buffer_capacity);
            data_bytes = program.buffer_word_count * sizeof(std::uint32_t);
            std::vector<std::uint32_t> words(program.buffer_word_count, 0u);
            for (const erhe::sdf::Sdf_glsl_buffer_entry& entry : program.buffer_entries) {
                std::copy(entry.data->words.begin(), entry.data->words.end(), words.begin() + static_cast<std::ptrdiff_t>(entry.word_offset));
            }
            data_buffer = make_host_buffer(data_bytes, erhe::graphics::Buffer_usage::storage, "sdf lit test sdf_buffer");
            const std::span<std::byte> span = data_buffer->map_bytes(0, data_bytes);
            std::memcpy(span.data(), words.data(), data_bytes);
            data_buffer->unmap();
            keep_alive.push_back(data_buffer);
        }

        Scene_pass_resources::Pass_state pass_state = m_pass_resources->begin_pass(base, glm::uvec4{0xffffffffu, 0u, 0u, 0u}, {}, nullptr, Environment_axis_words{});
        encoder.set_buffer(sdf_interface.sdf_draw_block.get_binding_target(),       draw_buffer.get(),      0, draw_bytes,      sdf_draw_buffer_binding_point);
        encoder.set_buffer(sdf_interface.sdf_parameters_block.get_binding_target(), parameter_buffer.get(), 0, parameter_bytes, sdf_parameters_buffer_binding_point);
        if (data_buffer) {
            encoder.set_buffer(sdf_interface.sdf_buffer_block.get_binding_target(), data_buffer.get(), 0, data_bytes, sdf_buffer_binding_point);
        }
        const Vertex_input_entry& empty_vertex_input = m_mesh_memory->get_empty_vertex_input();
        const bool front_face_flip = glm::determinant(linear) < 0.0f;
        erhe::graphics::Render_pipeline* pipeline = m_sdf_pipeline->get_pipeline_for(
            render_pass.get_descriptor(),
            &erhe::graphics::Color_blend_state::color_blend_disabled,
            stages,
            empty_vertex_input.vertex_input.get(),
            &empty_vertex_input.vertex_format,
            front_face_flip
        );
        EXPECT_NE(pipeline, nullptr);
        if (pipeline != nullptr) {
            encoder.set_render_pipeline(*pipeline);
            encoder.set_viewport_rect(base.viewport.x, base.viewport.y, base.viewport.width, base.viewport.height);
            encoder.set_scissor_rect (base.viewport.x, base.viewport.y, base.viewport.width, base.viewport.height);
            encoder.draw_primitives(erhe::graphics::Primitive_type::triangle, 0, 36);
        }
        m_pass_resources->end_pass(pass_state, encoder);
    }

    // One view of `meshes` (lit, opaque) and `sdf_draws`.
    [[nodiscard]] auto render(const std::vector<std::shared_ptr<erhe::scene::Mesh>>& meshes, std::span<const Sdf_lit_draw> sdf_draws) -> Lit_image
    {
        erhe::graphics::Device& graphics_device = device();
        const bool reverse_depth = graphics_device.get_reverse_depth();
        const erhe::math::Coordinate_conventions conventions = graphics_device.get_info().coordinate_conventions;

        const std::shared_ptr<erhe::graphics::Texture> color_target = make_color_target(c_view_size, c_view_size, erhe::dataformat::Format::format_32_vec4_float);
        const std::shared_ptr<erhe::graphics::Texture> depth_target = std::make_shared<erhe::graphics::Texture>(
            graphics_device,
            erhe::graphics::Texture_create_info{
                .device      = graphics_device,
                .usage_mask  =
                    erhe::graphics::Image_usage_flag_bit_mask::depth_stencil_attachment |
                    erhe::graphics::Image_usage_flag_bit_mask::transfer_src,
                .type        = erhe::graphics::Texture_type::texture_2d,
                .pixelformat = erhe::dataformat::Format::format_d32_sfloat,
                .width       = c_view_size,
                .height      = c_view_size,
                .debug_label = erhe::utility::Debug_label{"sdf lit test depth"}
            }
        );
        erhe::graphics::Render_pass_descriptor descriptor{};
        descriptor.color_attachments[0].texture       = color_target.get();
        descriptor.color_attachments[0].clear_value   = std::array<double, 4>{ -1.0, -1.0, -1.0, 1.0 };
        descriptor.color_attachments[0].load_action   = erhe::graphics::Load_action::Clear;
        descriptor.color_attachments[0].store_action  = erhe::graphics::Store_action::Store;
        descriptor.color_attachments[0].usage_before  = erhe::graphics::Image_usage_flag_bit_mask::transfer_src;
        descriptor.color_attachments[0].layout_before = erhe::graphics::Image_layout::transfer_src_optimal;
        descriptor.color_attachments[0].usage_after   = erhe::graphics::Image_usage_flag_bit_mask::transfer_src;
        descriptor.color_attachments[0].layout_after  = erhe::graphics::Image_layout::transfer_src_optimal;
        descriptor.depth_attachment.texture           = depth_target.get();
        descriptor.depth_attachment.clear_value[0]    = reverse_depth ? 0.0 : 1.0;
        descriptor.depth_attachment.load_action       = erhe::graphics::Load_action::Clear;
        descriptor.depth_attachment.store_action      = erhe::graphics::Store_action::Store;
        descriptor.depth_attachment.usage_before      = erhe::graphics::Image_usage_flag_bit_mask::depth_stencil_attachment;
        descriptor.depth_attachment.layout_before     = erhe::graphics::Image_layout::undefined;
        descriptor.depth_attachment.usage_after       = erhe::graphics::Image_usage_flag_bit_mask::transfer_src;
        descriptor.depth_attachment.layout_after      = erhe::graphics::Image_layout::transfer_src_optimal;
        descriptor.render_target_width                = c_view_size;
        descriptor.render_target_height               = c_view_size;
        descriptor.debug_label                        = erhe::utility::Debug_label{"sdf lit test view"};

        const erhe::math::Viewport viewport{0, 0, c_view_size, c_view_size};
        const erhe::scene::Camera_snapshot camera_snapshot{*m_camera};
        const Camera_view_input view_input{
            .camera   = &camera_snapshot,
            .viewport = viewport
        };
        const std::vector<std::span<const std::shared_ptr<erhe::scene::Mesh>>> mesh_spans{
            std::span<const std::shared_ptr<erhe::scene::Mesh>>{meshes}
        };
        erhe::graphics::Base_render_pipeline* pipelines[] = { m_mesh_pipeline.get() };
        std::vector<std::shared_ptr<erhe::graphics::Buffer>> keep_alive;

        submit_and_wait(
            [&](erhe::graphics::Command_buffer& command_buffer) {
                m_material_set->update(command_buffer);
                erhe::graphics::Render_pass              render_pass{graphics_device, descriptor};
                erhe::graphics::Render_command_encoder   encoder = graphics_device.make_render_command_encoder(command_buffer);
                const erhe::graphics::Scoped_render_pass scoped{render_pass, command_buffer};
                encoder.set_viewport_rect(0, 0, c_view_size, c_view_size);
                encoder.set_scissor_rect (0, 0, c_view_size, c_view_size);
                const Base_render_parameters base{
                    .render_encoder    = encoder,
                    .render_pass       = &render_pass,
                    .viewport          = viewport,
                    .views             = std::span<const Camera_view_input>{&view_input, 1},
                    .light_projections = &m_light_projections,
                    .material_source   = m_material_set.get(),
                    .reverse_depth     = reverse_depth,
                    .depth_range       = conventions.native_depth_range,
                    .conventions       = conventions,
                    .debug_label       = "sdf lit test view"
                };
                if (!meshes.empty()) {
                    m_forward_renderer->render(
                        Forward_renderer::Render_parameters{
                            .base                   = base,
                            .mesh_spans             = mesh_spans,
                            .base_render_pipelines  = std::span<erhe::graphics::Base_render_pipeline*>{pipelines},
                            .blending_mode_policy   = Blending_mode_policy::opaque_primitives_only,
                            .shadow_filter          = 0,
                            .shadow_bias            = 1,
                            .shadow_technique       = 0,
                            .shadow_depth_bits      = get_shadow_depth_bits_axis(m_shadow_map_format),
                            .specular_anti_aliasing = Specular_anti_aliasing::off
                        }
                    );
                }
                for (const Sdf_lit_draw& draw : sdf_draws) {
                    draw_sdf(command_buffer, encoder, render_pass, base, draw, keep_alive);
                }
            }
        );

        Lit_image image{};
        image.size = c_view_size;
        const std::vector<float> rgba = read_texture_rgba32f(*color_target);
        image.color.resize(static_cast<std::size_t>(c_view_size) * static_cast<std::size_t>(c_view_size));
        for (std::size_t i = 0, end = image.color.size(); i < end; ++i) {
            image.color[i] = glm::vec4{rgba[i * 4], rgba[(i * 4) + 1], rgba[(i * 4) + 2], rgba[(i * 4) + 3]};
        }
        image.depth = read_texture_depth32f(*depth_target);
        return image;
    }

    // The view space point of a pixel center and its depth buffer value, for the current camera.
    [[nodiscard]] auto get_view_position(const int x, const int y, const float depth) -> glm::vec3
    {
        erhe::graphics::Device& graphics_device = device();
        const erhe::math::Coordinate_conventions conventions = graphics_device.get_info().coordinate_conventions;
        const erhe::scene::Camera_snapshot camera_snapshot{*m_camera};
        const erhe::math::Viewport viewport{0, 0, c_view_size, c_view_size};
        const glm::mat4 clip_from_camera = camera_snapshot.projection_transforms(viewport, graphics_device.get_reverse_depth(), conventions.native_depth_range, conventions).clip_from_camera.get_matrix();
        const float     ndc_x = ((2.0f * (static_cast<float>(x) + 0.5f)) / static_cast<float>(c_view_size)) - 1.0f;
        const float     ndc_y = ((2.0f * (static_cast<float>(y) + 0.5f)) / static_cast<float>(c_view_size)) - 1.0f;
        const float     ndc_z = (conventions.native_depth_range == erhe::math::Depth_range::negative_one_to_one) ? ((2.0f * depth) - 1.0f) : depth;
        const glm::vec4 view  = glm::inverse(clip_from_camera) * glm::vec4{ndc_x, ndc_y, ndc_z, 1.0f};
        return glm::vec3{view} / view.w;
    }

    // Writes the image as an RGBA8 PNG under the GPU test results directory; the uncovered pixels black.
    static void write_png(const Lit_image& image, const char* name)
    {
        std::vector<std::byte> bytes(image.color.size() * 4u);
        for (std::size_t i = 0, end = image.color.size(); i < end; ++i) {
            const glm::vec4 c = (image.color[i].r >= 0.0f) ? glm::clamp(image.color[i], glm::vec4{0.0f}, glm::vec4{1.0f}) : glm::vec4{0.0f, 0.0f, 0.0f, 1.0f};
            for (int channel = 0; channel < 4; ++channel) {
                bytes[(i * 4u) + static_cast<std::size_t>(channel)] = static_cast<std::byte>(static_cast<uint8_t>(std::lround((channel == 3) ? 255.0f : (c[channel] * 255.0f))));
            }
        }
        const std::filesystem::path directory = erhe::graphics::test::get_results_directory();
        std::error_code error_code;
        std::filesystem::create_directories(directory, error_code);
        const std::filesystem::path path = directory / std::filesystem::path{name};
        const std::unique_ptr<erhe::graphics::Image_writer> writer = erhe::graphics::Image_writer::create();
        const bool written = writer->write_png(path, image.size, image.size, image.size * 4, erhe::dataformat::Format::format_8_vec4_unorm, std::span<const std::byte>{bytes});
        if (written) {
            get_log()->info("Sdf_lit: wrote {}", path.string());
        }
    }

    Mesh_memory_config                                                    m_mesh_memory_config{};
    std::unique_ptr<Mesh_memory>                                          m_mesh_memory;
    Program_interface_config                                              m_program_interface_config{};
    std::unique_ptr<Program_interface>                                    m_program_interface;
    std::unique_ptr<Shader_variant_cache>                                 m_shader_variant_cache;
    std::shared_ptr<erhe::graphics::Texture>                              m_fallback_texture;
    std::unique_ptr<erhe::graphics::Sampler>                              m_fallback_sampler;
    std::unique_ptr<Material_set>                                         m_material_set;
    std::unique_ptr<Scene_pass_resources>                                 m_pass_resources;
    std::unique_ptr<Forward_renderer>                                     m_forward_renderer;
    std::unique_ptr<Shadow_renderer>                                      m_shadow_renderer;
    std::unique_ptr<erhe::graphics::Base_render_pipeline>                 m_mesh_pipeline;
    std::unique_ptr<erhe::graphics::Base_render_pipeline>                 m_sdf_pipeline;
    std::map<std::string, std::unique_ptr<erhe::graphics::Shader_stages>> m_sdf_stages;
    std::vector<std::shared_ptr<Material>>                                m_materials;
    std::vector<std::shared_ptr<erhe::graphics::Texture>>                 m_textures;
    std::shared_ptr<erhe::scene::Camera>                                  m_camera;
    std::vector<std::shared_ptr<erhe::scene::Light>>                      m_lights;
    Light_set                                                             m_light_set;
    Light_projections                                                     m_light_projections;
    std::shared_ptr<erhe::graphics::Texture>                              m_shadow_map;
    std::vector<std::unique_ptr<erhe::graphics::Render_pass>>             m_shadow_render_passes;
    erhe::dataformat::Format                                              m_shadow_map_format{erhe::dataformat::Format::format_undefined};
};

// The lit variant of every descriptor's test function compiles and links, with the light, shadow and texture
// paths of the variant in the key.
TEST_F(Sdf_lit, compiles)
{
    erhe::primitive::Material_create_info create_info{.name = "sdf lit compiles"};
    std::shared_ptr<Material> material = make_material(create_info);
    const std::shared_ptr<erhe::graphics::Texture> texture = make_texture(
        4, 1, [](int, int, int, int) { return glm::u8vec4{128, 128, 255, 255}; }, "sdf lit compiles texture"
    );
    const erhe::primitive::Material_texture_samplers& samplers = material->get_data().texture_samplers;
    material->set_slot_texture(samplers.base_color, texture);
    material->set_slot_texture(samplers.normal,     texture);
    material->set_slot_texture(samplers.emissive,   texture);

    set_lights(
        {
            make_light(erhe::scene::Light_type::directional, glm::vec3{1.0f, 2.0f, 1.0f}, glm::vec3{0.0f}, 1.0f, false),
            make_light(erhe::scene::Light_type::point,       glm::vec3{0.0f, 1.0f, 1.0f}, glm::vec3{0.0f}, 1.0f, false)
        },
        Light_count_limits::uniform(0, 1)
    );
    Shader_key environment_key = get_environment_key();
    environment_key.set(Shader_int::SHADOW_FILTER, 2);
    const Material* const materials[] = { material.get() };
    const Shader_key key = make_sdf_raymarch_key(environment_key, std::span<const Material* const>{materials});

    std::size_t compiled = 0;
    for (const erhe::sdf::Sdf_function_descriptor& descriptor : erhe::sdf::get_sdf_function_descriptors()) {
        SCOPED_TRACE(descriptor.name);
        const std::shared_ptr<const erhe::sdf::Sdf_function> function = descriptor.make(
            erhe::sdf::make_sdf_test_inputs(descriptor, nullptr),
            erhe::sdf::Sdf_parameter_values{descriptor}
        );
        erhe::sdf::Sdf_glsl_emitter emitter{};
        const erhe::sdf::Sdf_glsl_program program = emitter.emit(*function);
        if (!program.unsupported.empty()) {
            continue; // no GLSL form; the host never compiles it
        }
        erhe::graphics::Shader_stages_prototype prototype = build_sdf_prototype(program, key);
        EXPECT_TRUE(prototype.is_valid()) << descriptor.name << ": the lit SDF variant does not compile";
        ++compiled;
    }
    EXPECT_GT(compiled, std::size_t{0});
    get_log()->info("Sdf_lit.compiles: {} descriptors", compiled);
}

// An sdf3d_sphere and a mesh sphere of the same radius and material, one directional and one point light.
TEST_F(Sdf_lit, matches_mesh)
{
    constexpr float radius = 0.5f;
    erhe::primitive::Material_create_info create_info{.name = "sdf lit matches mesh"};
    create_info.values.base_color = glm::vec3{0.8f, 0.6f, 0.4f};
    create_info.values.roughness  = glm::vec2{0.4f, 0.4f};
    create_info.values.metallic   = 0.0f;
    const std::shared_ptr<Material> material = make_material(create_info);

    set_lights(
        {
            make_light(erhe::scene::Light_type::directional, glm::vec3{1.0f, 1.5f, 2.0f},  glm::vec3{0.0f}, 2.0f,  false),
            make_light(erhe::scene::Light_type::point,       glm::vec3{-1.2f, 0.4f, 1.4f}, glm::vec3{0.0f}, 6.0f,  false)
        },
        Light_count_limits::uniform(0, 1)
    );

    const std::vector<std::shared_ptr<erhe::scene::Mesh>> meshes{ make_sphere_mesh(radius, material) };
    const Lit_image mesh_image = render(meshes, {});

    Sdf_lit_draw draw{};
    draw.function     = make_function("sdf3d_sphere", {{"r", radius}});
    draw.box_min      = glm::vec3{-0.6f};
    draw.box_max      = glm::vec3{ 0.6f};
    draw.materials[0] = material.get();
    const Lit_image sdf_image = render({}, std::span<const Sdf_lit_draw>{&draw, 1});

    write_png(mesh_image, "sdf_lit_matches_mesh_mesh.png");
    write_png(sdf_image,  "sdf_lit_matches_mesh_sdf.png");

    // The surfaces' separation along the normal: the march tolerance at the hit (epsilon (1 + t),
    // erhe_sdf_raymarch.glsl) plus the mesh's chord sag.
    const float extent         = glm::length(draw.box_max - draw.box_min);
    const float march_distance = glm::length(draw.box_max - draw.box_min);
    const float tolerance      = (1.0e-4f * extent * (1.0f + march_distance)) + (radius * (1.0f - std::cos(glm::pi<float>() / 128.0f)));

    double      difference_sum = 0.0;
    std::size_t both           = 0;
    std::size_t mesh_covered   = 0;
    std::size_t sdf_covered    = 0;
    float       depth_max      = 0.0f;
    // The sphere's center is on the view axis, so the radial distance does not depend on the image's row order.
    const glm::vec3 center_in_view{0.0f, 0.0f, -2.5f};
    for (int y = 0; y < c_view_size; ++y) {
        for (int x = 0; x < c_view_size; ++x) {
            mesh_covered += mesh_image.covered(x, y) ? 1u : 0u;
            sdf_covered  += sdf_image .covered(x, y) ? 1u : 0u;
            if (!mesh_image.inside(x, y, 2) || !sdf_image.inside(x, y, 2)) {
                continue;
            }
            const glm::vec3 a = glm::clamp(glm::vec3{mesh_image.at(x, y)}, glm::vec3{0.0f}, glm::vec3{1.0f});
            const glm::vec3 b = glm::clamp(glm::vec3{sdf_image .at(x, y)}, glm::vec3{0.0f}, glm::vec3{1.0f});
            const glm::vec3 d = glm::abs(a - b);
            difference_sum += static_cast<double>(d.r + d.g + d.b) / 3.0;
            const float mesh_radius = glm::length(get_view_position(x, y, mesh_image.depth_at(x, y)) - center_in_view);
            const float sdf_radius  = glm::length(get_view_position(x, y, sdf_image .depth_at(x, y)) - center_in_view);
            depth_max = std::max(depth_max, std::abs(mesh_radius - sdf_radius));
            ++both;
        }
    }
    ASSERT_GT(both, std::size_t{1000}) << "mesh covers " << mesh_covered << ", SDF covers " << sdf_covered;
    const double mean_difference = difference_sum / static_cast<double>(both);
    get_log()->info(
        "Sdf_lit.matches_mesh: {} pixels compared (mesh {}, SDF {}), mean |difference| {:.5f} = {:.2f} / 255, max separation along the normal {:.6f} (tolerance {:.6f})",
        both, mesh_covered, sdf_covered, mean_difference, mean_difference * 255.0, depth_max, tolerance
    );
    EXPECT_LE(mean_difference, 8.0 / 255.0);
    EXPECT_LE(depth_max, tolerance);
}

// A mesh caster between a shadow-mapped directional light and the SDF darkens the pixels its shadow covers on the
// mesh receiver and no others.
TEST_F(Sdf_lit, receives_shadow)
{
    erhe::primitive::Material_create_info create_info{.name = "sdf lit receives shadow"};
    create_info.values.base_color = glm::vec3{0.9f, 0.9f, 0.9f};
    const std::shared_ptr<Material> material = make_material(create_info);

    // Top-down orthographic view of y in [-0.5, 0.2]: the receiver's top face y = 0, never the caster.
    set_orthographic_camera(glm::vec3{0.0f, 3.0f, 0.0f}, glm::vec3{0.0f}, glm::vec3{0.0f, 0.0f, -1.0f}, 1.0f, 2.8f, 3.5f);
    m_camera->set_shadow_range(4.0f);
    set_lights(
        { make_light(erhe::scene::Light_type::directional, glm::vec3{0.3f, 4.0f, 0.2f}, glm::vec3{0.0f}, 2.0f, true) },
        Light_count_limits::uniform(1, 0)
    );
    const std::vector<std::shared_ptr<erhe::scene::Mesh>> casters{
        make_box_mesh(glm::vec3{-0.3f, 0.5f, -0.2f}, glm::vec3{0.3f, 0.7f, 0.4f}, material, true)
    };
    render_shadow_map(casters);
    ASSERT_EQ(m_light_projections.light_projection_transforms.size(), 1u);
    ASSERT_TRUE(m_light_projections.light_projection_transforms.front().is_shadow_mapped());

    const std::vector<std::shared_ptr<erhe::scene::Mesh>> receivers{
        make_box_mesh(glm::vec3{-0.9f, -0.2f, -0.9f}, glm::vec3{0.9f, 0.0f, 0.9f}, material, false)
    };
    const Lit_image mesh_image = render(receivers, {});

    Sdf_lit_draw draw{};
    draw.function         = make_function("sdf3d_box", {{"sx", 0.9f}, {"sy", 0.1f}, {"sz", 0.9f}, {"r", 0.0f}});
    draw.world_from_local = glm::translate(glm::mat4{1.0f}, glm::vec3{0.0f, -0.1f, 0.0f});
    draw.box_min          = glm::vec3{-1.0f, -0.2f, -1.0f};
    draw.box_max          = glm::vec3{ 1.0f,  0.2f,  1.0f};
    draw.materials[0]     = material.get();
    const Lit_image sdf_image = render({}, std::span<const Sdf_lit_draw>{&draw, 1});

    write_png(mesh_image, "sdf_lit_receives_shadow_mesh.png");
    write_png(sdf_image,  "sdf_lit_receives_shadow_sdf.png");

    // Shadowed: below half of the brightest receiver pixel of the image.
    const auto luminance = [](const glm::vec4& c) { return (0.2126f * c.r) + (0.7152f * c.g) + (0.0722f * c.b); };
    float mesh_lit = 0.0f;
    float sdf_lit  = 0.0f;
    for (int y = 0; y < c_view_size; ++y) {
        for (int x = 0; x < c_view_size; ++x) {
            mesh_lit = std::max(mesh_lit, mesh_image.covered(x, y) ? luminance(mesh_image.at(x, y)) : 0.0f);
            sdf_lit  = std::max(sdf_lit,  sdf_image .covered(x, y) ? luminance(sdf_image .at(x, y)) : 0.0f);
        }
    }
    ASSERT_GT(mesh_lit, 0.0f);
    ASSERT_GT(sdf_lit,  0.0f);
    const auto mesh_shadowed = [&](const int x, const int y) { return luminance(mesh_image.at(x, y)) < (0.5f * mesh_lit); };
    const auto sdf_shadowed  = [&](const int x, const int y) { return luminance(sdf_image .at(x, y)) < (0.5f * sdf_lit ); };

    std::size_t compared        = 0;
    std::size_t mesh_shadow     = 0;
    std::size_t differing       = 0;
    for (int y = 1; y < (c_view_size - 1); ++y) {
        for (int x = 1; x < (c_view_size - 1); ++x) {
            if (!mesh_image.inside(x, y, 1) || !sdf_image.inside(x, y, 1)) {
                continue;
            }
            // The shadow's edge pixel, where either neighbour classifies otherwise, is not compared.
            const bool shadowed = mesh_shadowed(x, y);
            bool edge = false;
            for (const glm::ivec2 offset : { glm::ivec2{1, 0}, glm::ivec2{-1, 0}, glm::ivec2{0, 1}, glm::ivec2{0, -1} }) {
                edge = edge || (mesh_shadowed(x + offset.x, y + offset.y) != shadowed);
            }
            if (edge) {
                continue;
            }
            ++compared;
            mesh_shadow += shadowed ? 1u : 0u;
            differing   += (sdf_shadowed(x, y) != shadowed) ? 1u : 0u;
        }
    }
    get_log()->info("Sdf_lit.receives_shadow: {} pixels compared, {} in the mesh receiver's shadow, {} differ", compared, mesh_shadow, differing);
    ASSERT_GT(compared, std::size_t{10000});
    ASSERT_GT(mesh_shadow, compared / 20u) << "the caster's shadow is not on the receiver";
    ASSERT_LT(mesh_shadow, compared / 2u)  << "the receiver is not lit around the shadow";
    EXPECT_EQ(differing, std::size_t{0});
}

// Two ids, two materials: each region shades with its own slot.
TEST_F(Sdf_lit, material_by_id)
{
    erhe::primitive::Material_create_info red_info{.name = "sdf lit red"};
    red_info.values.base_color = glm::vec3{1.0f, 0.0f, 0.0f};
    red_info.values.bxdf_model = erhe::primitive::Bxdf_model::unlit;
    erhe::primitive::Material_create_info blue_info{.name = "sdf lit blue"};
    blue_info.values.base_color = glm::vec3{0.0f, 0.0f, 1.0f};
    blue_info.values.bxdf_model = erhe::primitive::Bxdf_model::unlit;
    erhe::primitive::Material_create_info grey_info{.name = "sdf lit grey"};
    grey_info.values.base_color = glm::vec3{0.5f, 0.5f, 0.5f};
    grey_info.values.bxdf_model = erhe::primitive::Bxdf_model::unlit;
    const std::shared_ptr<Material> red  = make_material(red_info);
    const std::shared_ptr<Material> blue = make_material(blue_info);
    const std::shared_ptr<Material> grey = make_material(grey_info);
    set_lights({}, Light_count_limits::uniform(0, 0));

    // The test inputs of a union: the box (id 1) at the origin, the sphere (id 2) at x = 0.5.
    Sdf_lit_draw draw{};
    draw.function     = make_function("sdf3d_boolean", {});
    draw.box_min      = glm::vec3{-0.6f, -0.5f, -0.5f};
    draw.box_max      = glm::vec3{ 1.0f,  0.5f,  0.5f};
    draw.materials    = { grey.get(), red.get(), blue.get(), grey.get(), grey.get(), grey.get(), grey.get(), grey.get() };
    set_perspective_camera(glm::vec3{0.2f, 0.0f, 3.0f}, glm::vec3{0.2f, 0.0f, 0.0f}, glm::vec3{0.0f, 1.0f, 0.0f});
    const Lit_image image = render({}, std::span<const Sdf_lit_draw>{&draw, 1});

    std::size_t red_count   = 0;
    std::size_t blue_count  = 0;
    std::size_t other_count = 0;
    int         red_x_min   = c_view_size;
    int         blue_x_max  = -1;
    for (int y = 0; y < c_view_size; ++y) {
        for (int x = 0; x < c_view_size; ++x) {
            if (!image.covered(x, y)) {
                continue;
            }
            const glm::vec3 c{image.at(x, y)};
            if (glm::all(glm::lessThan(glm::abs(c - glm::vec3{1.0f, 0.0f, 0.0f}), glm::vec3{1.0e-3f}))) {
                ++red_count;
                red_x_min = std::min(red_x_min, x);
            } else if (glm::all(glm::lessThan(glm::abs(c - glm::vec3{0.0f, 0.0f, 1.0f}), glm::vec3{1.0e-3f}))) {
                ++blue_count;
                blue_x_max = std::max(blue_x_max, x);
            } else {
                ++other_count;
            }
        }
    }
    get_log()->info("Sdf_lit.material_by_id: {} red (id 1), {} blue (id 2), {} other pixels", red_count, blue_count, other_count);
    EXPECT_GT(red_count,  std::size_t{1000});
    EXPECT_GT(blue_count, std::size_t{1000});
    EXPECT_EQ(other_count, std::size_t{0});
    // The box is the left part of the union and the sphere the right (the image's x may run either way).
    EXPECT_NE(red_x_min, blue_x_max);
}

// A function with buffer data: the program compiles with ERHE_SDF_RAYMARCH_BUFFER, sdf_buffer is bound at point 5 and
// the draw covers the same pixels as the parameter-slot sphere of the same radius.
TEST_F(Sdf_lit, buffer_data)
{
    constexpr float radius = 0.5f;
    erhe::primitive::Material_create_info create_info{.name = "sdf lit buffer data"};
    create_info.values.bxdf_model = erhe::primitive::Bxdf_model::unlit;
    const std::shared_ptr<Material> material = make_material(create_info);
    set_lights({}, Light_count_limits::uniform(0, 0));

    Sdf_lit_draw buffer_draw{};
    buffer_draw.function     = std::make_shared<Buffer_sphere_function>(radius);
    buffer_draw.box_min      = glm::vec3{-0.6f};
    buffer_draw.box_max      = glm::vec3{ 0.6f};
    buffer_draw.materials[0] = material.get();
    {
        erhe::sdf::Sdf_glsl_emitter emitter{};
        const erhe::sdf::Sdf_glsl_program program = emitter.emit(*buffer_draw.function);
        ASSERT_EQ(program.buffer_entries.size(), std::size_t{1});
    }
    Sdf_lit_draw parameter_draw = buffer_draw;
    parameter_draw.function     = make_function("sdf3d_sphere", {{"r", radius}});

    const Lit_image buffer_image    = render({}, std::span<const Sdf_lit_draw>{&buffer_draw, 1});
    const Lit_image parameter_image = render({}, std::span<const Sdf_lit_draw>{&parameter_draw, 1});
    std::size_t buffer_covered    = 0;
    std::size_t parameter_covered = 0;
    std::size_t different         = 0;
    for (int y = 0; y < c_view_size; ++y) {
        for (int x = 0; x < c_view_size; ++x) {
            buffer_covered    += buffer_image   .covered(x, y) ? 1u : 0u;
            parameter_covered += parameter_image.covered(x, y) ? 1u : 0u;
            different         += (buffer_image.covered(x, y) != parameter_image.covered(x, y)) ? 1u : 0u;
        }
    }
    get_log()->info("Sdf_lit.buffer_data: buffer sphere covers {} pixels, parameter sphere {}, {} differ", buffer_covered, parameter_covered, different);
    EXPECT_GT(buffer_covered, std::size_t{1000});
    EXPECT_EQ(different, std::size_t{0});
}

// The placeholder coordinate and its ray differentials against a mesh box with the same coordinates; a material
// without the texture beside a textured one; a material without a normal map beside one with a normal map.
TEST_F(Sdf_lit, textured)
{
    // Distinct flat colors per mip level, each level's quadrants at two brightnesses (the placeholder scale shows).
    const std::array<glm::vec3, 7> level_colors{
        glm::vec3{1.0f, 0.0f, 0.0f}, glm::vec3{0.0f, 1.0f, 0.0f}, glm::vec3{0.0f, 0.0f, 1.0f}, glm::vec3{1.0f, 1.0f, 0.0f},
        glm::vec3{1.0f, 0.0f, 1.0f}, glm::vec3{0.0f, 1.0f, 1.0f}, glm::vec3{1.0f, 1.0f, 1.0f}
    };
    const std::shared_ptr<erhe::graphics::Texture> level_texture = make_texture(
        64,
        7,
        [&level_colors](const int level, const int level_size, const int x, const int y) {
            const bool  bright = ((x < (level_size / 2)) != (y < (level_size / 2))) || (level_size == 1);
            const float scale  = bright ? 1.0f : 0.5f;
            const glm::vec3 c  = level_colors[static_cast<std::size_t>(level)] * scale;
            return glm::u8vec4{
                static_cast<uint8_t>(std::lround(c.r * 255.0f)),
                static_cast<uint8_t>(std::lround(c.g * 255.0f)),
                static_cast<uint8_t>(std::lround(c.b * 255.0f)),
                255
            };
        },
        "sdf lit mip levels"
    );
    const erhe::primitive::Material_sampler_state nearest{
        .min_filter  = erhe::graphics::Filter::nearest,
        .mag_filter  = erhe::graphics::Filter::nearest,
        .mipmap_mode = erhe::graphics::Sampler_mipmap_mode::nearest
    };

    erhe::primitive::Material_create_info textured_info{.name = "sdf lit textured"};
    textured_info.values.bxdf_model = erhe::primitive::Bxdf_model::unlit;
    const std::shared_ptr<Material> textured = make_material(textured_info);
    textured->set_slot_texture(textured->get_data().texture_samplers.base_color, level_texture);
    textured->set_slot_sampler(textured->get_data().texture_samplers.base_color, nearest);
    set_lights({}, Light_count_limits::uniform(0, 0));

    // 1. The level and the scale against a mesh box with the same coordinates, near and far.
    Sdf_lit_draw box_draw{};
    box_draw.function     = make_function("sdf3d_box", {{"sx", 0.5f}, {"sy", 0.5f}, {"sz", 0.5f}, {"r", 0.0f}});
    box_draw.box_min      = glm::vec3{-0.6f};
    box_draw.box_max      = glm::vec3{ 0.6f};
    box_draw.materials[0] = textured.get();
    const std::vector<std::shared_ptr<erhe::scene::Mesh>> box_meshes{
        make_box_mesh(glm::vec3{-0.5f}, glm::vec3{0.5f}, textured, false)
    };
    std::array<bool, 7> levels_seen{};
    const auto classify = [&level_colors](const glm::vec3& c) -> int {
        int   best          = -1;
        float best_distance = 0.02f;
        for (std::size_t level = 0; level < level_colors.size(); ++level) {
            for (const float scale : { 1.0f, 0.5f }) {
                const float distance = glm::length(c - (level_colors[level] * scale));
                if (distance < best_distance) {
                    best          = static_cast<int>(level);
                    best_distance = distance;
                }
            }
        }
        return best;
    };
    for (const float distance : { 1.6f, 9.0f }) {
        SCOPED_TRACE(fmt::format("camera distance {}", distance));
        set_perspective_camera(glm::normalize(glm::vec3{0.5f, 0.4f, 1.0f}) * distance, glm::vec3{0.0f}, glm::vec3{0.0f, 1.0f, 0.0f});
        const Lit_image mesh_image = render(box_meshes, {});
        const Lit_image sdf_image  = render({}, std::span<const Sdf_lit_draw>{&box_draw, 1});
        std::size_t compared = 0;
        std::size_t matching = 0;
        for (int y = 0; y < c_view_size; ++y) {
            for (int x = 0; x < c_view_size; ++x) {
                if (!mesh_image.inside(x, y, 2) || !sdf_image.inside(x, y, 2)) {
                    continue;
                }
                const glm::vec3 a{mesh_image.at(x, y)};
                const glm::vec3 b{sdf_image .at(x, y)};
                const int level = classify(a);
                if (level >= 0) {
                    levels_seen[static_cast<std::size_t>(level)] = true;
                }
                ++compared;
                matching += (glm::length(a - b) < 0.02f) ? 1u : 0u;
            }
        }
        const double fraction = (compared > 0) ? (static_cast<double>(matching) / static_cast<double>(compared)) : 0.0;
        get_log()->info("Sdf_lit.textured: camera distance {}: {} of {} pixels show the mesh's texel ({:.4f})", distance, matching, compared, fraction);
        ASSERT_GT(compared, std::size_t{100});
        EXPECT_GE(fraction, 0.97);
    }
    const std::size_t level_count = static_cast<std::size_t>(std::count(levels_seen.begin(), levels_seen.end(), true));
    EXPECT_GE(level_count, std::size_t{2}) << "the views show one mip level only";

    // 2. A material without the texture beside the textured one shades with its constant color. The region map:
    // the same union with two constant materials.
    erhe::primitive::Material_create_info red_info{.name = "sdf lit region red"};
    red_info.values.base_color = glm::vec3{1.0f, 0.0f, 0.0f};
    red_info.values.bxdf_model = erhe::primitive::Bxdf_model::unlit;
    erhe::primitive::Material_create_info green_info{.name = "sdf lit constant green"};
    green_info.values.base_color = glm::vec3{0.1f, 0.9f, 0.2f};
    green_info.values.bxdf_model = erhe::primitive::Bxdf_model::unlit;
    const std::shared_ptr<Material> red   = make_material(red_info);
    const std::shared_ptr<Material> green = make_material(green_info);
    set_perspective_camera(glm::vec3{0.2f, 0.3f, 2.5f}, glm::vec3{0.2f, 0.0f, 0.0f}, glm::vec3{0.0f, 1.0f, 0.0f});
    Sdf_lit_draw union_draw{};
    union_draw.function = make_function("sdf3d_boolean", {});
    union_draw.box_min  = glm::vec3{-0.6f, -0.5f, -0.5f};
    union_draw.box_max  = glm::vec3{ 1.0f,  0.5f,  0.5f};
    union_draw.materials = { red.get(), red.get(), green.get(), red.get(), red.get(), red.get(), red.get(), red.get() };
    const Lit_image region_image = render({}, std::span<const Sdf_lit_draw>{&union_draw, 1});
    union_draw.materials[1] = textured.get();
    const Lit_image textured_image = render({}, std::span<const Sdf_lit_draw>{&union_draw, 1});
    {
        std::size_t green_region   = 0;
        std::size_t green_constant = 0;
        std::size_t box_region     = 0;
        std::size_t box_textured   = 0;
        for (int y = 0; y < c_view_size; ++y) {
            for (int x = 0; x < c_view_size; ++x) {
                if (!region_image.covered(x, y)) {
                    continue;
                }
                const glm::vec3 region{region_image.at(x, y)};
                const glm::vec3 c{textured_image.at(x, y)};
                if (glm::length(region - glm::vec3{0.1f, 0.9f, 0.2f}) < 1.0e-3f) {
                    ++green_region;
                    green_constant += (glm::length(c - glm::vec3{0.1f, 0.9f, 0.2f}) < 1.0e-3f) ? 1u : 0u;
                } else {
                    ++box_region;
                    box_textured += (classify(c) >= 0) ? 1u : 0u;
                }
            }
        }
        get_log()->info(
            "Sdf_lit.textured: untextured id: {} of {} pixels show the constant color; textured id: {} of {} pixels show a texel",
            green_constant, green_region, box_textured, box_region
        );
        ASSERT_GT(green_region, std::size_t{1000});
        ASSERT_GT(box_region,   std::size_t{1000});
        EXPECT_EQ(green_constant, green_region);
        EXPECT_GE(static_cast<double>(box_textured), 0.97 * static_cast<double>(box_region));
    }

    // 3. A lit material without a normal map beside one with a normal map keeps its geometric normal: its pixels
    // equal those of the same draw where no material has a normal map, while the normal map moves the other's.
    // The map tilts the normal toward -T, away from the light.
    set_lights(
        { make_light(erhe::scene::Light_type::directional, glm::vec3{1.0f, 1.5f, 2.0f}, glm::vec3{0.0f}, 2.0f, false) },
        Light_count_limits::uniform(0, 1)
    );
    const std::shared_ptr<erhe::graphics::Texture> normal_texture = make_texture(
        4, 1, [](int, int, int, int) { return glm::u8vec4{32, 128, 200, 255}; }, "sdf lit tilted normal"
    );
    erhe::primitive::Material_create_info lit_info{.name = "sdf lit plain"};
    lit_info.values.base_color = glm::vec3{0.7f, 0.7f, 0.7f};
    const std::shared_ptr<Material> plain_box    = make_material(lit_info);
    const std::shared_ptr<Material> plain_sphere = make_material(lit_info);
    const std::shared_ptr<Material> mapped_box   = make_material(lit_info);
    mapped_box->set_slot_texture(mapped_box->get_data().texture_samplers.normal, normal_texture);
    union_draw.materials = { plain_box.get(), plain_box.get(), plain_sphere.get(), plain_box.get(), plain_box.get(), plain_box.get(), plain_box.get(), plain_box.get() };
    const Lit_image plain_image = render({}, std::span<const Sdf_lit_draw>{&union_draw, 1});
    union_draw.materials[0] = mapped_box.get();
    union_draw.materials[1] = mapped_box.get();
    const Lit_image mapped_image = render({}, std::span<const Sdf_lit_draw>{&union_draw, 1});
    {
        std::size_t sphere_region = 0;
        float       sphere_max    = 0.0f;
        std::size_t box_region    = 0;
        double      box_sum       = 0.0;
        for (int y = 0; y < c_view_size; ++y) {
            for (int x = 0; x < c_view_size; ++x) {
                if (!region_image.covered(x, y)) {
                    continue;
                }
                const glm::vec3 region{region_image.at(x, y)};
                const float     difference = glm::length(glm::vec3{plain_image.at(x, y)} - glm::vec3{mapped_image.at(x, y)});
                if (glm::length(region - glm::vec3{0.1f, 0.9f, 0.2f}) < 1.0e-3f) {
                    ++sphere_region;
                    sphere_max = std::max(sphere_max, difference);
                } else {
                    ++box_region;
                    box_sum += difference;
                }
            }
        }
        const double box_mean = (box_region > 0) ? (box_sum / static_cast<double>(box_region)) : 0.0;
        get_log()->info(
            "Sdf_lit.textured: without a normal map: max difference {:.6f} over {} pixels; with the normal map: mean difference {:.4f} over {} pixels",
            sphere_max, sphere_region, box_mean, box_region
        );
        ASSERT_GT(sphere_region, std::size_t{1000});
        EXPECT_LE(sphere_max, 1.0f / 255.0f);
        EXPECT_GT(box_mean, 0.02) << "the normal map does not act";
    }
}

} // namespace erhe::scene_renderer::test
