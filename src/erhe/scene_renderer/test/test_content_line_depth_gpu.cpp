// Content edge line depth against the filled surface (doc/erhe/scene_renderer.md "Edge line depth").
//
// Each case fills two large faces that meet at one edge along world x (depth writes on), then draws the edge through
// Content_wide_line_renderer with the depth test on, and returns the fraction of the line's pixels (the line drawn
// without the fill) that pass.

#include "gpu_test_fixture.hpp"
#include "scene_renderer_test_logging.hpp"

#include "erhe_scene_renderer/camera_buffer.hpp"
#include "erhe_scene_renderer/content_wide_line_interface.hpp"
#include "erhe_scene_renderer/content_wide_line_renderer.hpp"
#include "erhe_scene_renderer/content_wide_line_view_writer.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_scene_renderer/primitive_buffer.hpp"
#include "erhe_scene_renderer/generated/mesh_memory_config.hpp"

#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_log/log.hpp"
#include "erhe_math/viewport.hpp"
#include "erhe_primitive/buffer_mesh.hpp"
#include "erhe_primitive/edge_line_vertex.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/projection.hpp"

#include <fmt/format.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace erhe::scene_renderer::test {

using erhe::graphics::test::Gpu_test;

namespace {

constexpr int   c_target_size      = 256;
constexpr float c_line_width       = -3.0f;
constexpr float c_line_bias_margin = 1024.0f;
constexpr float c_fov_y            = 1.0f;

enum class Fold : unsigned int
{
    concave, // valley: each face rises away from the edge
    convex,  // ridge: each face falls away from the edge
    flat
};

enum class Depth_convention : unsigned int
{
    reverse,
    forward
};

class Depth_case
{
public:
    Fold             fold;
    float            face_slope_degrees;
    float            view_elevation_degrees;
    float            view_distance;
    float            z_near;
    Depth_convention depth_convention;
    float            occluder_height{0.0f}; // > 0: a flat quad that far above the edge plane, drawn with the fill
};

// The coverage numbers at info, on a logger of the test's own (logs/log.txt and the console).
[[nodiscard]] auto get_log() -> const std::shared_ptr<spdlog::logger>&
{
    static const std::shared_ptr<spdlog::logger> log = []() {
        std::shared_ptr<spdlog::logger> logger = erhe::log::make_logger("erhe.scene_renderer.test.line_depth");
        logger->set_level(spdlog::level::info);
        return logger;
    }();
    return log;
}

[[nodiscard]] auto shader_path() -> std::filesystem::path
{
    return std::filesystem::path{ERHE_SCENE_RENDERER_TEST_REPO_ROOT} / "res" / "shaders";
}

[[nodiscard]] auto to_glsl_float(const float value) -> std::string
{
    return fmt::format("uintBitsToFloat(0x{:08x}u)", std::bit_cast<uint32_t>(value));
}

[[nodiscard]] auto get_eye(const Depth_case& depth_case) -> glm::vec3
{
    const float elevation = glm::radians(depth_case.view_elevation_degrees);
    return depth_case.view_distance * glm::vec3{0.0f, std::sin(elevation), std::cos(elevation)};
}

// Height of the face on the near (z > 0) or far (z < 0) side at distance z from the edge.
[[nodiscard]] auto face_height(const Fold fold, const float slope, const float z) -> float
{
    switch (fold) {
        case Fold::concave: return  slope * std::fabs(z);
        case Fold::convex:  return -slope * std::fabs(z);
        case Fold::flat:    return 0.0f;
    }
    return 0.0f;
}

} // anonymous namespace

class Content_line_depth_gpu_test : public Gpu_test
{
protected:
    void SetUp() override
    {
        Gpu_test::SetUp();

        initialize_scene_renderer_test_logging();

        erhe::graphics::Device& graphics_device = device();
        m_interface = std::make_unique<Content_wide_line_interface>(graphics_device, nullptr, 1);

        using namespace erhe::graphics;
        Shader_stages_create_info create_info{
            .name             = "content_line_ribbon",
            .struct_types     = {m_interface->edge_line_vertex_struct.get(), &m_interface->view_camera_struct},
            .interface_blocks = {m_interface->edge_line_vertex_buffer_block.get(), &m_interface->view_block},
            .fragment_outputs = &m_interface->fragment_outputs,
            .no_vertex_input  = true,
            .shaders = {
                { Shader_type::vertex_shader,   shader_path() / "content_line_ribbon.vert"        },
                { Shader_type::fragment_shader, shader_path() / "content_line_after_compute.frag" }
            },
            .bind_group_layout = m_interface->bind_group_layout.get(),
        };
        Shader_stages_prototype prototype = build_shader_stages(graphics_device, create_info);
        ASSERT_TRUE(prototype.is_valid()) << "content_line_ribbon failed to compile";
        m_stages = std::make_unique<Shader_stages>(graphics_device, std::move(prototype));

        m_renderer = make_content_wide_line_renderer(graphics_device, *m_interface, Content_wide_line_shader_set{.single_view = m_stages.get()});
        ASSERT_TRUE(m_renderer);

        m_mesh_memory = std::make_unique<Mesh_memory>(m_mesh_memory_config, graphics_device);
        m_camera      = std::make_shared<erhe::scene::Camera>("camera");
        m_empty_layout = std::make_unique<Bind_group_layout>(
            graphics_device,
            Bind_group_layout_create_info{.bindings = {}, .debug_label = erhe::utility::Debug_label{"content line depth fill"}, .uses_texture_heap = false}
        );
    }

    void TearDown() override
    {
        m_mesh.reset();
        m_camera.reset();
        m_renderer.reset();
        m_mesh_memory.reset();
        m_stages.reset();
        m_empty_layout.reset();
        m_interface.reset();
        Gpu_test::TearDown();
    }

    [[nodiscard]] auto get_reverse_depth(const Depth_case& depth_case) const -> bool
    {
        return depth_case.depth_convention == Depth_convention::reverse;
    }

    void set_camera(const Depth_case& depth_case)
    {
        erhe::scene::Projection projection{};
        projection.projection_type = erhe::scene::Projection::Type::perspective_vertical;
        projection.fov_y           = c_fov_y;
        projection.set_z_near(depth_case.z_near);
        projection.set_z_far(1000.0f);
        m_camera->set_projection(projection);
        m_camera->set_world_from_node(glm::inverse(glm::lookAt(get_eye(depth_case), glm::vec3{0.0f}, glm::vec3{0.0f, 1.0f, 0.0f})));
    }

    // Edge x in [-L, L] at the origin; face A on the near side (z > 0), face B on the far side.
    [[nodiscard]] auto get_edge_half_length(const Depth_case& depth_case) const -> float { return 0.4f * depth_case.view_distance; }
    [[nodiscard]] auto get_face_depth      (const Depth_case& depth_case) const -> float { return 0.3f * depth_case.view_distance; }

    void make_edge_mesh(const Depth_case& depth_case)
    {
        const float     slope       = std::tan(glm::radians(depth_case.face_slope_degrees));
        const float     half_length = get_edge_half_length(depth_case);
        const float     face_depth  = get_face_depth(depth_case);
        const glm::vec3 position_a{-half_length, 0.0f, 0.0f};
        const glm::vec3 position_b{ half_length, 0.0f, 0.0f};
        const glm::vec3 near_point{0.0f, face_height(depth_case.fold, slope,  face_depth),  face_depth};
        const glm::vec3 far_point {0.0f, face_height(depth_case.fold, slope, -face_depth), -face_depth};
        // Up-facing normals: the near face's normal is cross(edge, near direction) flipped, the far face's not.
        const glm::vec3 edge_direction{1.0f, 0.0f, 0.0f};
        const erhe::primitive::Edge_line_face face_a{
            .normal       = glm::normalize(glm::cross(near_point, edge_direction)),
            .center       = near_point * 0.5f,
            .walks_a_to_b = true
        };
        const erhe::primitive::Edge_line_face face_b{
            .normal       = glm::normalize(glm::cross(edge_direction, far_point)),
            .center       = far_point * 0.5f,
            .walks_a_to_b = false
        };
        std::array<float, 2 * erhe::primitive::edge_line_vertex_float_count> floats{};
        erhe::primitive::write_edge_line_endpoints(position_a, position_b, &face_a, &face_b, face_a.normal, face_b.normal, floats.data());

        erhe::primitive::Buffer_mesh buffer_mesh{};
        erhe::primitive::Buffer_sink_allocation allocation = m_mesh_memory->allocate_vertex_buffer_range(
            m_mesh_memory->vertex_format_edge_line.streams.front(), 2
        );
        buffer_mesh.edge_line_vertex_buffer_range = allocation.range;
        buffer_mesh.edge_line_vertex_allocation   = std::move(allocation.allocation);
        std::vector<uint8_t> bytes(sizeof(floats));
        std::memcpy(bytes.data(), floats.data(), sizeof(floats));
        m_mesh_memory->enqueue_vertex_data(buffer_mesh.edge_line_vertex_buffer_range, std::move(bytes));
        m_mesh = std::make_shared<erhe::scene::Mesh>("edge");
        m_mesh->add_primitive(std::make_shared<erhe::primitive::Primitive>(std::move(buffer_mesh)));
    }

    [[nodiscard]] auto get_clip_from_world(const Depth_case& depth_case) -> glm::mat4
    {
        const erhe::scene::Camera_snapshot camera_snapshot{*m_camera};
        const erhe::math::Coordinate_conventions& conventions = device().get_info().coordinate_conventions;
        return build_per_view_camera(
            camera_snapshot,
            erhe::math::Viewport{0, 0, c_target_size, c_target_size},
            1.0f,
            get_reverse_depth(depth_case),
            conventions.native_depth_range,
            conventions
        ).clip_from_world;
    }

    // The fill triangles in clip space: two quads wider than the edge, and the occluder quad.
    [[nodiscard]] auto make_fill_clip_positions(const Depth_case& depth_case) -> std::vector<glm::vec4>
    {
        const float slope      = std::tan(glm::radians(depth_case.face_slope_degrees));
        const float x          = 1.5f * get_edge_half_length(depth_case);
        const float face_depth = get_face_depth(depth_case);
        std::vector<glm::vec3> world;
        const auto add_quad = [&world](const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3) {
            world.insert(world.end(), {p0, p1, p2, p0, p2, p3});
        };
        for (const float z : {face_depth, -face_depth}) {
            const float y = face_height(depth_case.fold, slope, z);
            add_quad(glm::vec3{-x, 0.0f, 0.0f}, glm::vec3{x, 0.0f, 0.0f}, glm::vec3{x, y, z}, glm::vec3{-x, y, z});
        }
        if (depth_case.occluder_height > 0.0f) {
            // Out to twice where the ray from the edge to the eye rises through it, short of the eye.
            const float h      = depth_case.occluder_height;
            const float near_z = std::min(
                std::max(face_depth, 2.0f * h / std::tan(glm::radians(depth_case.view_elevation_degrees))),
                0.9f * get_eye(depth_case).z
            );
            add_quad(glm::vec3{-x, h, near_z}, glm::vec3{x, h, near_z}, glm::vec3{x, h, -face_depth}, glm::vec3{-x, h, -face_depth});
        }
        const glm::mat4 clip_from_world = get_clip_from_world(depth_case);
        std::vector<glm::vec4> clip;
        for (const glm::vec3& p : world) {
            clip.push_back(clip_from_world * glm::vec4{p, 1.0f});
        }
        return clip;
    }

    [[nodiscard]] auto make_fill_stages(const std::vector<glm::vec4>& clip_positions) -> std::unique_ptr<erhe::graphics::Shader_stages>
    {
        std::string positions;
        for (const glm::vec4& p : clip_positions) {
            positions += fmt::format(
                "{}vec4({}, {}, {}, {})",
                positions.empty() ? "" : ", ",
                to_glsl_float(p.x), to_glsl_float(p.y), to_glsl_float(p.z), to_glsl_float(p.w)
            );
        }
        static constexpr const char* vertex_source = R"glsl(
void main()
{
    vec4 positions[FILL_VERTEX_COUNT] = vec4[FILL_VERTEX_COUNT](FILL_CLIP_POSITIONS);
    gl_Position = positions[gl_VertexID];
}
)glsl";
        static constexpr const char* fragment_source = R"glsl(
void main()
{
    out_color = vec4(0.0, 0.0, 1.0, 1.0);
}
)glsl";
        erhe::graphics::Shader_stages_create_info create_info{
            .name             = "content_line_depth_fill",
            .defines          = {
                {"FILL_VERTEX_COUNT",   std::to_string(clip_positions.size())},
                {"FILL_CLIP_POSITIONS", positions}
            },
            .fragment_outputs = &m_interface->fragment_outputs,
            .no_vertex_input  = true,
            .shaders = {
                { erhe::graphics::Shader_type::vertex_shader,   std::string_view{vertex_source}   },
                { erhe::graphics::Shader_type::fragment_shader, std::string_view{fragment_source} }
            },
            .bind_group_layout = m_empty_layout.get()
        };
        erhe::graphics::Shader_stages_prototype prototype = erhe::graphics::build_shader_stages(device(), create_info);
        EXPECT_TRUE(prototype.is_valid()) << "fill shader failed to compile";
        if (!prototype.is_valid()) {
            return {};
        }
        return std::make_unique<erhe::graphics::Shader_stages>(device(), std::move(prototype));
    }

    // Lit line pixels, drawn after the fill (with_fill) or alone.
    [[nodiscard]] auto count_line_pixels(const Depth_case& depth_case, const bool with_fill) -> int
    {
        erhe::graphics::Device& graphics_device = device();
        const erhe::dataformat::Format depth_format = find_depth32f_format();
        const bool reverse_depth = get_reverse_depth(depth_case);

        const std::shared_ptr<erhe::graphics::Texture> color_target = make_color_target(c_target_size, c_target_size);
        const std::shared_ptr<erhe::graphics::Texture> depth_target = std::make_shared<erhe::graphics::Texture>(
            graphics_device,
            erhe::graphics::Texture_create_info{
                .device      = graphics_device,
                .usage_mask  =
                    erhe::graphics::Image_usage_flag_bit_mask::depth_stencil_attachment |
                    erhe::graphics::Image_usage_flag_bit_mask::transfer_src,
                .type        = erhe::graphics::Texture_type::texture_2d,
                .pixelformat = depth_format,
                .width       = c_target_size,
                .height      = c_target_size,
                .debug_label = erhe::utility::Debug_label{"content line depth"}
            }
        );
        erhe::graphics::Render_pass_descriptor descriptor{};
        descriptor.color_attachments[0].texture       = color_target.get();
        descriptor.color_attachments[0].clear_value   = std::array<double, 4>{ 0.0, 0.0, 0.0, 1.0 };
        descriptor.color_attachments[0].load_action   = erhe::graphics::Load_action::Clear;
        descriptor.color_attachments[0].store_action  = erhe::graphics::Store_action::Store;
        descriptor.color_attachments[0].usage_before  = erhe::graphics::Image_usage_flag_bit_mask::transfer_src;
        descriptor.color_attachments[0].layout_before = erhe::graphics::Image_layout::transfer_src_optimal;
        descriptor.color_attachments[0].usage_after   = erhe::graphics::Image_usage_flag_bit_mask::transfer_src;
        descriptor.color_attachments[0].layout_after  = erhe::graphics::Image_layout::transfer_src_optimal;
        descriptor.depth_attachment.texture        = depth_target.get();
        descriptor.depth_attachment.clear_value[0] = reverse_depth ? 0.0 : 1.0;
        descriptor.depth_attachment.load_action    = erhe::graphics::Load_action::Clear;
        descriptor.depth_attachment.store_action   = erhe::graphics::Store_action::Store;
        descriptor.depth_attachment.usage_before   = erhe::graphics::Image_usage_flag_bit_mask::depth_stencil_attachment;
        descriptor.depth_attachment.layout_before  = erhe::graphics::Image_layout::undefined;
        descriptor.depth_attachment.usage_after    = erhe::graphics::Image_usage_flag_bit_mask::transfer_src;
        descriptor.depth_attachment.layout_after   = erhe::graphics::Image_layout::transfer_src_optimal;
        descriptor.render_target_width  = c_target_size;
        descriptor.render_target_height = c_target_size;
        descriptor.debug_label = erhe::utility::Debug_label{"content line depth"};

        // The editor's edge line depth test (less or equal, reversed for reverse depth).
        const erhe::graphics::Compare_operation depth_compare = erhe::graphics::get_depth_function(erhe::graphics::Compare_operation::less_or_equal, reverse_depth);
        erhe::graphics::Color_blend_state       color_blend   = erhe::graphics::Color_blend_state::color_blend_disabled;

        std::unique_ptr<erhe::graphics::Shader_stages>   fill_stages;
        std::unique_ptr<erhe::graphics::Render_pipeline> fill_pipeline;
        const std::vector<glm::vec4> fill_positions = make_fill_clip_positions(depth_case);
        if (with_fill) {
            fill_stages = make_fill_stages(fill_positions);
            if (!fill_stages) {
                return -1;
            }
            erhe::graphics::Render_pipeline_create_info pipeline_create_info;
            pipeline_create_info.base.input_assembly                    = erhe::graphics::Input_assembly_state::triangle;
            pipeline_create_info.base.rasterization                     = erhe::graphics::Rasterization_state::cull_mode_none;
            pipeline_create_info.base.depth_stencil.depth_test_enable   = true;
            pipeline_create_info.base.depth_stencil.depth_write_enable  = true;
            pipeline_create_info.base.depth_stencil.depth_compare_op    = depth_compare;
            pipeline_create_info.base.depth_stencil.stencil_test_enable = false;
            pipeline_create_info.base.bind_group_layout                 = m_empty_layout.get();
            pipeline_create_info.base.color_blend                       = &color_blend;
            pipeline_create_info.shader_stages                          = fill_stages.get();
            pipeline_create_info.vertex_input                           = nullptr;
            pipeline_create_info.set_format_from_render_pass(descriptor);
            fill_pipeline = std::make_unique<erhe::graphics::Render_pipeline>(graphics_device, pipeline_create_info);
            EXPECT_TRUE(fill_pipeline->is_valid());
        }

        erhe::graphics::Depth_stencil_state line_depth_stencil{};
        line_depth_stencil.depth_test_enable   = true;
        line_depth_stencil.depth_write_enable  = false;
        line_depth_stencil.depth_compare_op    = depth_compare;
        line_depth_stencil.stencil_test_enable = false;
        erhe::graphics::Base_render_pipeline line_pipeline{
            graphics_device,
            erhe::graphics::Base_render_pipeline_create_info{
                .debug_label    = erhe::utility::Debug_label{"content line depth"},
                .input_assembly = erhe::graphics::Input_assembly_state::triangle,
                .rasterization  = erhe::graphics::Rasterization_state::cull_mode_none,
                .depth_stencil  = line_depth_stencil
            }
        };

        const erhe::scene::Camera_snapshot camera_snapshot{*m_camera};
        const Camera_view_input view_input{
            .camera      = &camera_snapshot,
            .viewport    = erhe::math::Viewport{0, 0, c_target_size, c_target_size},
            .pixel_scale = 1.0f
        };
        submit_and_wait(
            [&](erhe::graphics::Command_buffer& command_buffer) {
                m_mesh_memory->flush(command_buffer);
                m_renderer->begin_frame();
                m_renderer->set_view_params(
                    std::span<const Camera_view_input>{&view_input, 1},
                    reverse_depth,
                    graphics_device.get_info().coordinate_conventions.native_depth_range,
                    c_line_bias_margin,
                    graphics_device.get_info().coordinate_conventions
                );
                const Primitive_interface_settings line_settings{
                    .color_source    = Primitive_color_source::constant_color,
                    .constant_color0 = glm::vec4{1.0f, 1.0f, 1.0f, 1.0f}
                };
                m_renderer->add_mesh(*m_mesh_memory, *m_mesh, 0, line_settings, c_line_width, 0.0f, 0);
                {
                    erhe::graphics::Render_pass            render_pass{graphics_device, descriptor};
                    erhe::graphics::Render_command_encoder encoder = graphics_device.make_render_command_encoder(command_buffer);
                    const erhe::graphics::Scoped_render_pass scoped{render_pass, command_buffer};
                    encoder.set_viewport_rect(0, 0, c_target_size, c_target_size);
                    encoder.set_scissor_rect (0, 0, c_target_size, c_target_size);
                    if (fill_pipeline) {
                        encoder.set_bind_group_layout(m_empty_layout.get());
                        encoder.set_render_pipeline(*fill_pipeline);
                        encoder.draw_primitives(erhe::graphics::Primitive_type::triangle, 0, fill_positions.size());
                    }
                    m_renderer->render(encoder, render_pass, line_pipeline, &color_blend, 0);
                }
                m_renderer->end_frame();
            }
        );

        const std::vector<uint8_t> pixels = read_texture_rgba8(*color_target);
        EXPECT_EQ(pixels.size(), static_cast<std::size_t>(c_target_size) * static_cast<std::size_t>(c_target_size) * 4u);
        int lit = 0;
        for (std::size_t i = 0; (i + 3) < pixels.size(); i += 4) {
            if (pixels[i] > 127u) {
                ++lit;
            }
        }
        return lit;
    }

    // The fraction of the line's pixels that pass the depth test against the fill.
    [[nodiscard]] auto measure_coverage(const Depth_case& depth_case) -> float
    {
        set_camera(depth_case);
        make_edge_mesh(depth_case);
        const int expected = count_line_pixels(depth_case, false);
        const int visible  = count_line_pixels(depth_case, true);
        EXPECT_GT(expected, 300) << "the line spans most of the target";
        const float coverage = (expected > 0) ? (static_cast<float>(visible) / static_cast<float>(expected)) : 0.0f;
        get_log()->info("coverage {} ({} of {} pixels)", coverage, visible, expected);
        return coverage;
    }

    // World distance along the view ray that the shader's bias (erhe_line_surface_bias.glsl) moves the edge midpoint
    // of a flat case: margin * ulp(window depth) * tilt in NDC, over the NDC depth gradient along the ray.
    [[nodiscard]] auto get_flat_bias_distance(const Depth_case& depth_case) -> double
    {
        set_camera(depth_case);
        const glm::dmat4 clip_from_world{get_clip_from_world(depth_case)};
        const glm::dvec3 eye_direction = glm::normalize(glm::dvec3{get_eye(depth_case)});
        const auto ndc_z = [&clip_from_world](const glm::dvec3& p) -> double {
            const glm::dvec4 clip = clip_from_world * glm::dvec4{p, 1.0};
            return clip.z / clip.w;
        };
        const double z            = ndc_z(glm::dvec3{0.0});
        const double ndc_scale    = (device().get_info().coordinate_conventions.native_depth_range == erhe::math::Depth_range::negative_one_to_one) ? 2.0 : 1.0;
        const double window_depth = (ndc_scale > 1.5) ? ((0.5 * z) + 0.5) : z;
        const double ulp          = std::exp2(std::floor(std::log2(std::fabs(window_depth))) - 23.0);
        const double n_dot_v      = eye_direction.y;
        const double tilt         = std::clamp(std::sqrt(1.0 - (n_dot_v * n_dot_v)) / n_dot_v, 1.0, 8.0);
        const double bias_ndc     = static_cast<double>(c_line_bias_margin) * ulp * tilt * ndc_scale;
        const double step         = 1.0e-3 * static_cast<double>(depth_case.view_distance);
        const double gradient     = std::fabs(ndc_z(eye_direction * step) - z) / step;
        return bias_ndc / gradient;
    }

    std::unique_ptr<Content_wide_line_interface>       m_interface;
    std::unique_ptr<erhe::graphics::Shader_stages>     m_stages;
    std::unique_ptr<erhe::graphics::Bind_group_layout> m_empty_layout;
    std::unique_ptr<Content_wide_line_renderer>        m_renderer;
    Mesh_memory_config                                 m_mesh_memory_config{};
    std::unique_ptr<Mesh_memory>                       m_mesh_memory;
    std::shared_ptr<erhe::scene::Mesh>                 m_mesh;
    std::shared_ptr<erhe::scene::Camera>               m_camera;
};

namespace {

constexpr float c_min_coverage = 0.95f;

constexpr std::array<Depth_convention, 2> c_depth_conventions{Depth_convention::reverse, Depth_convention::forward};

[[nodiscard]] auto c_str(const Depth_convention depth_convention) -> const char*
{
    return (depth_convention == Depth_convention::reverse) ? "reverse depth" : "forward depth";
}

} // anonymous namespace

// A valley of two 3 degree faces seen 8 degrees above the edge plane: the near face is seen at 5 degrees.
TEST_F(Content_line_depth_gpu_test, concave_edge_at_shallow_angle_is_continuous)
{
    if (find_depth32f_format() == erhe::dataformat::Format::format_undefined) {
        GTEST_SKIP() << "no pure 32-bit-float depth-renderable format available on this device";
    }
    for (const Depth_convention depth_convention : c_depth_conventions) {
        const float coverage = measure_coverage(Depth_case{Fold::concave, 3.0f, 8.0f, 20.0f, 0.1f, depth_convention});
        EXPECT_GT(coverage, c_min_coverage) << c_str(depth_convention);
    }
}

TEST_F(Content_line_depth_gpu_test, convex_edge_at_shallow_angle_is_continuous)
{
    if (find_depth32f_format() == erhe::dataformat::Format::format_undefined) {
        GTEST_SKIP() << "no pure 32-bit-float depth-renderable format available on this device";
    }
    for (const Depth_convention depth_convention : c_depth_conventions) {
        const float coverage = measure_coverage(Depth_case{Fold::convex, 3.0f, 8.0f, 20.0f, 0.1f, depth_convention});
        EXPECT_GT(coverage, c_min_coverage) << c_str(depth_convention);
    }
}

// Coplanar faces 3 degrees below the eye: the bias alone keeps the line in front.
TEST_F(Content_line_depth_gpu_test, flat_edge_at_grazing_angle_is_continuous)
{
    if (find_depth32f_format() == erhe::dataformat::Format::format_undefined) {
        GTEST_SKIP() << "no pure 32-bit-float depth-renderable format available on this device";
    }
    for (const Depth_convention depth_convention : c_depth_conventions) {
        const float coverage = measure_coverage(Depth_case{Fold::flat, 0.0f, 3.0f, 20.0f, 0.1f, depth_convention});
        EXPECT_GT(coverage, c_min_coverage) << c_str(depth_convention);
    }
}

// A surface four bias distances in front of the edge (along the view ray) hides it; one a quarter of the bias in front
// does not, so the bias is the size the include states.
TEST_F(Content_line_depth_gpu_test, surface_in_front_hides_the_edge)
{
    if (find_depth32f_format() == erhe::dataformat::Format::format_undefined) {
        GTEST_SKIP() << "no pure 32-bit-float depth-renderable format available on this device";
    }
    for (const Depth_convention depth_convention : c_depth_conventions) {
        Depth_case depth_case{Fold::flat, 0.0f, 8.0f, 20.0f, 0.1f, depth_convention};
        const double bias_distance = get_flat_bias_distance(depth_case);
        const double sin_elevation = std::sin(glm::radians(static_cast<double>(depth_case.view_elevation_degrees)));
        get_log()->info("{}: bias distance {} at distance {}", c_str(depth_convention), bias_distance, depth_case.view_distance);

        depth_case.occluder_height = static_cast<float>(4.0 * bias_distance * sin_elevation);
        EXPECT_LT(measure_coverage(depth_case), 0.05f) << c_str(depth_convention) << ", occluder 4 bias distances in front";

        depth_case.occluder_height = static_cast<float>(0.25 * bias_distance * sin_elevation);
        EXPECT_GT(measure_coverage(depth_case), c_min_coverage) << c_str(depth_convention) << ", occluder a quarter bias distance in front";
    }
}

// The concave case at near planes 10x apart covers the same; reverse depth only, where the depth buffer's resolution
// along the ray (and with it the bias) does not depend on the near plane.
TEST_F(Content_line_depth_gpu_test, concave_edge_coverage_independent_of_near_plane)
{
    if (find_depth32f_format() == erhe::dataformat::Format::format_undefined) {
        GTEST_SKIP() << "no pure 32-bit-float depth-renderable format available on this device";
    }
    const float coverage_near = measure_coverage(Depth_case{Fold::concave, 3.0f, 8.0f, 20.0f, 0.03f, Depth_convention::reverse});
    const float coverage_far  = measure_coverage(Depth_case{Fold::concave, 3.0f, 8.0f, 20.0f, 0.3f,  Depth_convention::reverse});
    EXPECT_GT(coverage_near, c_min_coverage);
    EXPECT_GT(coverage_far,  c_min_coverage);
    EXPECT_NEAR(coverage_near, coverage_far, 0.02f);
}

} // namespace erhe::scene_renderer::test
