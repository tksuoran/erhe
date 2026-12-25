// Indexed edge lines against endpoint pairs (doc/erhe/scene_renderer.md "Indexed edge lines").

#include "gpu_test_fixture.hpp"
#include "scene_renderer_test_logging.hpp"

#include "erhe_scene_renderer/camera_buffer.hpp"
#include "erhe_scene_renderer/content_wide_line_interface.hpp"
#include "erhe_scene_renderer/content_wide_line_renderer.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_scene_renderer/primitive_buffer.hpp"
#include "erhe_scene_renderer/generated/mesh_memory_config.hpp"

#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_math/viewport.hpp"
#include "erhe_primitive/buffer_mesh.hpp"
#include "erhe_primitive/edge_line_vertex.hpp"
#include "erhe_primitive/indexed_edge_lines.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/projection.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <span>
#include <vector>

namespace erhe::scene_renderer::test {

using erhe::graphics::test::Gpu_test;
using erhe::primitive::Indexed_edge;
using erhe::primitive::Indexed_edge_range;
using erhe::primitive::indexed_edge_no_vertex;

namespace {

constexpr int c_target_width  = 256;
constexpr int c_target_height = 256;

[[nodiscard]] auto shader_path() -> std::filesystem::path
{
    return std::filesystem::path{ERHE_SCENE_RENDERER_TEST_REPO_ROOT} / "res" / "shaders";
}

const std::array<glm::vec3, 4> c_positions{
    glm::vec3{-0.6f, -0.5f,  0.0f},
    glm::vec3{ 0.6f, -0.5f,  0.0f},
    glm::vec3{ 0.0f,  0.5f,  0.0f},
    glm::vec3{ 0.8f,  0.5f, -0.5f}
};

// The edges of A (v0 v1 v2) and B (v2 v1 v3), each once, walked as their first triangle winds them.
const std::array<Indexed_edge, 5> c_edges{
    Indexed_edge{.a = 0, .b = 1, .third_a = 2, .third_b = indexed_edge_no_vertex},
    Indexed_edge{.a = 1, .b = 2, .third_a = 0, .third_b = 3},
    Indexed_edge{.a = 2, .b = 0, .third_a = 1, .third_b = indexed_edge_no_vertex},
    Indexed_edge{.a = 1, .b = 3, .third_a = 2, .third_b = indexed_edge_no_vertex},
    Indexed_edge{.a = 3, .b = 2, .third_a = 1, .third_b = indexed_edge_no_vertex}
};

// The list's level 1: other edges, so drawing the wrong level draws different pixels.
const std::array<Indexed_edge, 2> c_level_1_edges{
    Indexed_edge{.a = 0, .b = 3, .third_a = 1, .third_b = indexed_edge_no_vertex},
    Indexed_edge{.a = 3, .b = 0, .third_a = 2, .third_b = indexed_edge_no_vertex}
};

[[nodiscard]] auto face_normal(const uint32_t a, const uint32_t b, const uint32_t c) -> glm::vec3
{
    return glm::normalize(glm::cross(c_positions[b] - c_positions[a], c_positions[c] - c_positions[a]));
}

[[nodiscard]] auto face_center(const uint32_t a, const uint32_t b, const uint32_t c) -> glm::vec3
{
    return (c_positions[a] + c_positions[b] + c_positions[c]) / 3.0f;
}

} // anonymous namespace

class Content_line_indexed_gpu_test : public Gpu_test
{
protected:
    void SetUp() override
    {
        Gpu_test::SetUp();

        initialize_scene_renderer_test_logging();

        erhe::graphics::Device& graphics_device = device();
        m_interface = std::make_unique<Content_wide_line_interface>(graphics_device, nullptr, 1);

        using namespace erhe::graphics;
        {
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
        }
        {
            Shader_stages_create_info create_info{
                .name             = "content_line_ribbon_indexed",
                .defines          = {{"ERHE_USE_INDEXED_EDGES", "1"}},
                .struct_types     = {&m_interface->view_camera_struct},
                .interface_blocks = {
                    m_interface->indexed_edge_buffer_block.get(),
                    m_interface->edge_line_position_buffer_block.get(),
                    &m_interface->view_block
                },
                .fragment_outputs = &m_interface->fragment_outputs,
                .no_vertex_input  = true,
                .shaders = {
                    { Shader_type::vertex_shader,   shader_path() / "content_line_ribbon.vert"        },
                    { Shader_type::fragment_shader, shader_path() / "content_line_after_compute.frag" }
                },
                .bind_group_layout = m_interface->indexed_bind_group_layout.get(),
            };
            Shader_stages_prototype prototype = build_shader_stages(graphics_device, create_info);
            ASSERT_TRUE(prototype.is_valid()) << "content_line_ribbon_indexed failed to compile";
            m_indexed_stages = std::make_unique<Shader_stages>(graphics_device, std::move(prototype));
        }

        m_renderer = make_content_wide_line_renderer(
            graphics_device,
            *m_interface,
            Content_wide_line_shader_set{.single_view = m_stages.get(), .single_view_indexed = m_indexed_stages.get()}
        );
        ASSERT_TRUE(m_renderer);

        m_mesh_memory = std::make_unique<Mesh_memory>(m_mesh_memory_config, graphics_device);

        m_pairs_mesh         = make_pairs_mesh(c_edges);
        m_level_1_pairs_mesh = make_pairs_mesh(c_level_1_edges);
        m_indexed_mesh       = make_indexed_mesh();
        ASSERT_TRUE(m_indexed_mesh);

        m_camera = std::make_shared<erhe::scene::Camera>("camera");
        m_camera->set_world_from_node(glm::translate(glm::mat4{1.0f}, glm::vec3{0.0f, 0.0f, 3.0f}));
        erhe::scene::Projection projection{};
        projection.projection_type = erhe::scene::Projection::Type::perspective_vertical;
        projection.fov_y           = 1.0f;
        m_camera->set_projection(projection);
    }

    void TearDown() override
    {
        m_pairs_mesh.reset();
        m_level_1_pairs_mesh.reset();
        m_indexed_mesh.reset();
        m_dummy_list.reset();
        m_dummy_positions = erhe::primitive::Buffer_sink_allocation{};
        m_camera.reset();
        m_renderer.reset();
        m_mesh_memory.reset();
        m_indexed_stages.reset();
        m_stages.reset();
        m_interface.reset();
        Gpu_test::TearDown();
    }

    // The edges as endpoint pairs, endpoint a with face A's normal and b with face B's (A's for a boundary edge).
    [[nodiscard]] auto make_pairs_mesh(const std::span<const Indexed_edge> edges) -> std::shared_ptr<erhe::scene::Mesh>
    {
        std::vector<float> floats(edges.size() * 2 * erhe::primitive::edge_line_vertex_float_count);
        for (std::size_t i = 0; i < edges.size(); ++i) {
            const Indexed_edge& edge = edges[i];
            const bool boundary_edge = (edge.third_b == indexed_edge_no_vertex);
            const erhe::primitive::Edge_line_face face_a{
                .normal       = face_normal(edge.a, edge.b, edge.third_a),
                .center       = face_center(edge.a, edge.b, edge.third_a),
                .walks_a_to_b = true
            };
            const erhe::primitive::Edge_line_face face_b{
                .normal       = boundary_edge ? glm::vec3{0.0f} : face_normal(edge.b, edge.a, edge.third_b),
                .center       = boundary_edge ? glm::vec3{0.0f} : face_center(edge.b, edge.a, edge.third_b),
                .walks_a_to_b = false
            };
            erhe::primitive::write_edge_line_endpoints(
                c_positions[edge.a],
                c_positions[edge.b],
                &face_a,
                boundary_edge ? nullptr : &face_b,
                face_a.normal,
                face_a.normal,
                floats.data() + (i * 2 * erhe::primitive::edge_line_vertex_float_count)
            );
        }
        erhe::primitive::Buffer_mesh buffer_mesh{};
        erhe::primitive::Buffer_sink_allocation allocation = m_mesh_memory->allocate_vertex_buffer_range(
            m_mesh_memory->vertex_format_edge_line.streams.front(), 2 * edges.size()
        );
        buffer_mesh.edge_line_vertex_buffer_range = allocation.range;
        buffer_mesh.edge_line_vertex_allocation   = std::move(allocation.allocation);
        std::vector<uint8_t> bytes(floats.size() * sizeof(float));
        std::memcpy(bytes.data(), floats.data(), bytes.size());
        m_mesh_memory->enqueue_vertex_data(buffer_mesh.edge_line_vertex_buffer_range, std::move(bytes));

        std::shared_ptr<erhe::scene::Mesh> mesh = std::make_shared<erhe::scene::Mesh>("pairs");
        mesh->add_primitive(std::make_shared<erhe::primitive::Primitive>(std::move(buffer_mesh)));
        return mesh;
    }

    // The positions in stream 0 of the base vertex format, and the edge list with level 1 first. Dummy allocations
    // ahead of both put them at non-zero pool offsets.
    [[nodiscard]] auto make_indexed_mesh() -> std::shared_ptr<erhe::scene::Mesh>
    {
        const erhe::dataformat::Vertex_format& format = m_mesh_memory->vertex_format_not_skinned;
        const erhe::dataformat::Vertex_stream& stream = format.streams.front();
        const erhe::dataformat::Vertex_attribute* position = stream.find_attribute(erhe::dataformat::Vertex_attribute_usage::position, 0);
        EXPECT_NE(position, nullptr);
        if (position == nullptr) {
            return {};
        }
        m_dummy_positions = m_mesh_memory->allocate_vertex_buffer_range(stream, 7);
        erhe::primitive::Buffer_mesh buffer_mesh{};
        erhe::primitive::Buffer_sink_allocation allocation = m_mesh_memory->allocate_vertex_buffer_range(stream, c_positions.size());
        EXPECT_GT(allocation.range.byte_offset, 0u);
        std::vector<uint8_t> bytes(c_positions.size() * stream.stride);
        for (std::size_t i = 0; i < c_positions.size(); ++i) {
            std::memcpy(bytes.data() + (i * stream.stride) + position->offset, &c_positions[i], sizeof(glm::vec3));
        }
        m_mesh_memory->enqueue_vertex_data(allocation.range, std::move(bytes));
        buffer_mesh.vertex_buffer_ranges.push_back(allocation.range);
        buffer_mesh.vertex_allocations.push_back(std::move(allocation.allocation));
        buffer_mesh.vertex_input_key = m_mesh_memory->get_vertex_input_from_vertex_format(format).key;

        const erhe::primitive::Buffer_info buffer_info = m_mesh_memory->make_primitive_buffer_info();
        const std::array<Indexed_edge_range, 1> dummy_levels{Indexed_edge_range{.first = 0, .count = 3}};
        m_dummy_list = erhe::primitive::make_indexed_edge_lines(buffer_info, std::span<const Indexed_edge>{c_edges.data(), 3}, dummy_levels);

        std::vector<Indexed_edge> edges{c_level_1_edges.begin(), c_level_1_edges.end()};
        edges.insert(edges.end(), c_edges.begin(), c_edges.end());
        const std::array<Indexed_edge_range, 2> levels{
            Indexed_edge_range{.first = c_level_1_edges.size(), .count = c_edges.size()},
            Indexed_edge_range{.first = 0,                      .count = c_level_1_edges.size()}
        };
        std::shared_ptr<const erhe::primitive::Indexed_edge_lines> list = erhe::primitive::make_indexed_edge_lines(buffer_info, edges, levels);
        EXPECT_TRUE(list);
        if (!list) {
            return {};
        }
        EXPECT_GT(list->get_buffer_range().byte_offset, 0u);
        EXPECT_EQ(list->get_vertex_count(), c_positions.size());
        EXPECT_EQ(list->get_level_count(), 2u);
        EXPECT_EQ(list->get_level(7).first, 0u); // clamps to the last level

        std::shared_ptr<erhe::primitive::Primitive> primitive = std::make_shared<erhe::primitive::Primitive>(std::move(buffer_mesh));
        primitive->render_shape->set_indexed_edge_lines(list);
        std::shared_ptr<erhe::scene::Mesh> mesh = std::make_shared<erhe::scene::Mesh>("indexed");
        mesh->add_primitive(primitive);
        return mesh;
    }

    class Image
    {
    public:
        std::vector<uint8_t> colors;
        std::vector<float>   depths;
    };

    // Draws the mesh's edge lines and returns the target's RGBA8 pixels and depths.
    [[nodiscard]] auto draw(const erhe::scene::Mesh& mesh, const erhe::dataformat::Format depth_format, const std::size_t lod_level = 0) -> Image
    {
        erhe::graphics::Device& graphics_device = device();
        const std::shared_ptr<erhe::graphics::Texture> color_target = make_color_target(c_target_width, c_target_height);
        const std::shared_ptr<erhe::graphics::Texture> depth_target = std::make_shared<erhe::graphics::Texture>(
            graphics_device,
            erhe::graphics::Texture_create_info{
                .device      = graphics_device,
                .usage_mask  =
                    erhe::graphics::Image_usage_flag_bit_mask::depth_stencil_attachment |
                    erhe::graphics::Image_usage_flag_bit_mask::transfer_src,
                .type        = erhe::graphics::Texture_type::texture_2d,
                .pixelformat = depth_format,
                .width       = c_target_width,
                .height      = c_target_height,
                .debug_label = erhe::utility::Debug_label{"content line indexed depth"}
            }
        );
        const bool reverse_depth = graphics_device.get_info().coordinate_conventions.native_depth_range == erhe::math::Depth_range::zero_to_one;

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
        descriptor.render_target_width  = c_target_width;
        descriptor.render_target_height = c_target_height;
        descriptor.debug_label = erhe::utility::Debug_label{"content line indexed"};

        // Depth compare "always" with writes: every fragment lands, the last edge drawn over a pixel wins in both forms.
        erhe::graphics::Depth_stencil_state depth_stencil{};
        depth_stencil.depth_test_enable   = true;
        depth_stencil.depth_write_enable  = true;
        depth_stencil.depth_compare_op    = erhe::graphics::Compare_operation::always;
        depth_stencil.stencil_test_enable = false;
        erhe::graphics::Base_render_pipeline pipeline{
            graphics_device,
            erhe::graphics::Base_render_pipeline_create_info{
                .debug_label    = erhe::utility::Debug_label{"content line indexed"},
                .input_assembly = erhe::graphics::Input_assembly_state::triangle,
                .rasterization  = erhe::graphics::Rasterization_state::cull_mode_none,
                .depth_stencil  = depth_stencil
            }
        };
        erhe::graphics::Color_blend_state color_blend = erhe::graphics::Color_blend_state::color_blend_premultiplied;

        const erhe::math::Viewport viewport{0, 0, c_target_width, c_target_height};
        const erhe::scene::Camera_snapshot camera_snapshot{*m_camera};
        const Camera_view_input view_input{.camera = &camera_snapshot, .viewport = viewport, .pixel_scale = 1.0f};

        submit_and_wait(
            [&](erhe::graphics::Command_buffer& command_buffer) {
                m_mesh_memory->flush(command_buffer);
                m_renderer->begin_frame();
                m_renderer->set_view_params(
                    std::span<const Camera_view_input>{&view_input, 1},
                    reverse_depth,
                    graphics_device.get_info().coordinate_conventions.native_depth_range,
                    1024.0f,
                    graphics_device.get_info().coordinate_conventions
                );
                const Primitive_interface_settings line_settings{
                    .color_source    = Primitive_color_source::constant_color,
                    .constant_color0 = glm::vec4{1.0f, 1.0f, 1.0f, 1.0f}
                };
                m_renderer->add_mesh(*m_mesh_memory, mesh, lod_level, line_settings, -3.0f, 0.0f, 0);
                {
                    erhe::graphics::Render_pass            render_pass{graphics_device, descriptor};
                    erhe::graphics::Render_command_encoder encoder = graphics_device.make_render_command_encoder(command_buffer);
                    const erhe::graphics::Scoped_render_pass scoped{render_pass, command_buffer};
                    encoder.set_viewport_rect(0, 0, c_target_width, c_target_height);
                    encoder.set_scissor_rect (0, 0, c_target_width, c_target_height);
                    m_renderer->render(encoder, render_pass, pipeline, &color_blend, 0);
                }
                m_renderer->end_frame();
            }
        );
        return Image{.colors = read_texture_rgba8(*color_target), .depths = read_texture_depth32f(*depth_target)};
    }

    std::unique_ptr<Content_wide_line_interface>   m_interface;
    std::unique_ptr<erhe::graphics::Shader_stages> m_stages;
    std::unique_ptr<erhe::graphics::Shader_stages> m_indexed_stages;
    std::unique_ptr<Content_wide_line_renderer>    m_renderer;
    Mesh_memory_config                             m_mesh_memory_config{};
    std::unique_ptr<Mesh_memory>                   m_mesh_memory;
    erhe::primitive::Buffer_sink_allocation        m_dummy_positions;
    std::shared_ptr<const erhe::primitive::Indexed_edge_lines> m_dummy_list;
    std::shared_ptr<erhe::scene::Mesh>             m_pairs_mesh;
    std::shared_ptr<erhe::scene::Mesh>             m_level_1_pairs_mesh;
    std::shared_ptr<erhe::scene::Mesh>             m_indexed_mesh;
    std::shared_ptr<erhe::scene::Camera>           m_camera;
};

namespace {

// The face normals of the two forms differ in rounding alone (CPU against GPU normalize()), which moves a depth by
// far less than 1e-6; a wrong normal or interior side changes the bias and the ribbon planes.
void expect_same_image(const std::vector<uint8_t>& pairs_colors, const std::vector<float>& pairs_depths, const std::vector<uint8_t>& indexed_colors, const std::vector<float>& indexed_depths, const std::size_t min_lit_count)
{
    const std::size_t pixel_count = static_cast<std::size_t>(c_target_width) * static_cast<std::size_t>(c_target_height);
    ASSERT_EQ(pairs_colors.size(),   pixel_count * 4u);
    ASSERT_EQ(indexed_colors.size(), pixel_count * 4u);
    ASSERT_EQ(pairs_depths.size(),   pixel_count);
    ASSERT_EQ(indexed_depths.size(), pixel_count);
    constexpr float depth_tolerance = 1.0e-6f;
    const float     clear_depth     = pairs_depths.front();
    std::size_t lit_count              = 0;
    std::size_t color_difference_count = 0;
    std::size_t depth_difference_count = 0;
    float       max_depth_difference   = 0.0f;
    for (std::size_t pixel = 0; pixel < pixel_count; ++pixel) {
        if (pairs_colors[(pixel * 4u) + 0u] > 127u) {
            ++lit_count;
            EXPECT_NE(pairs_depths[pixel], clear_depth);
        }
        if (std::memcmp(pairs_colors.data() + (pixel * 4u), indexed_colors.data() + (pixel * 4u), 4u) != 0) {
            ++color_difference_count;
        }
        const float depth_difference = std::fabs(pairs_depths[pixel] - indexed_depths[pixel]);
        max_depth_difference = std::max(max_depth_difference, depth_difference);
        if (depth_difference > depth_tolerance) {
            ++depth_difference_count;
        }
    }
    EXPECT_GT(lit_count, min_lit_count);
    EXPECT_EQ(color_difference_count, 0u) << "of " << lit_count << " lit pixels";
    EXPECT_EQ(depth_difference_count, 0u) << "of " << lit_count << " lit pixels, largest difference " << max_depth_difference;
}

} // anonymous namespace

TEST_F(Content_line_indexed_gpu_test, indexed_edges_draw_as_endpoint_pairs)
{
    const erhe::dataformat::Format depth_format = find_depth32f_format();
    if (depth_format == erhe::dataformat::Format::format_undefined) {
        GTEST_SKIP() << "no pure 32-bit-float depth-renderable format available on this device";
    }
    const Image pairs   = draw(*m_pairs_mesh,   depth_format);
    const Image indexed = draw(*m_indexed_mesh, depth_format);
    // Five edges about 3 pixels wide and 80 .. 160 pixels long.
    expect_same_image(pairs.colors, pairs.depths, indexed.colors, indexed.depths, 1000u);
}

// A drawn optimized variant with a 4 level chain over a 2 level list: the feed's level edges are the list's levels,
// chain levels 2 and 3 clamped to its last, and a forced lod_level draws that level's edges.
TEST_F(Content_line_indexed_gpu_test, chain_levels_take_the_list_levels)
{
    const std::shared_ptr<erhe::primitive::Primitive>& primitive = m_indexed_mesh->get_primitives().front().primitive;
    {
        erhe::primitive::Buffer_mesh optimized{};
        optimized.triangle_fill_indices = erhe::primitive::Index_range{.first_index = 0, .index_count = 3};
        optimized.lod_chain.level_count = 4;
        primitive->publish_optimized_render_shape(std::make_shared<erhe::primitive::Primitive_render_shape>(std::move(optimized)));
    }

    const erhe::primitive::Buffer_mesh&       original     = primitive->render_shape->get_renderable_mesh();
    const erhe::primitive::Buffer_range&      list_range   = original.indexed_edge_lines->get_buffer_range();
    const erhe::primitive::Buffer_range&      position     = original.vertex_buffer_ranges.front();
    erhe::graphics::Buffer* const             list_buffer  = m_mesh_memory->get_vertex_buffer(list_range);
    erhe::graphics::Buffer* const             position_buffer = m_mesh_memory->get_vertex_buffer(position);
    const std::size_t level_0_offset = list_range.byte_offset + (c_level_1_edges.size() * erhe::primitive::indexed_edge_byte_size);
    const std::size_t level_1_offset = list_range.byte_offset;
    ASSERT_NE(list_buffer, nullptr);
    ASSERT_NE(position_buffer, nullptr);

    const Primitive_interface_settings line_settings{
        .color_source    = Primitive_color_source::constant_color,
        .constant_color0 = glm::vec4{1.0f, 1.0f, 1.0f, 1.0f}
    };
    for (const std::size_t lod_level : {std::size_t{0}, std::size_t{1}, std::size_t{3}}) {
        Content_wide_line_feed feed;
        Content_wide_line_renderer::prepare_mesh(*m_mesh_memory, *m_indexed_mesh, lod_level, line_settings, -3.0f, 0.0f, 0, Content_wide_line_draw_lists{}, feed);
        ASSERT_EQ(feed.records.size(), 1u);
        ASSERT_EQ(feed.level_edges.size(), 4u);
        for (std::size_t level = 0; level < 4; ++level) {
            const Content_wide_line_level_edges& edges = feed.level_edges[level];
            EXPECT_TRUE(edges.is_indexed()) << "level " << level;
            EXPECT_EQ(edges.edge_buffer, list_buffer) << "level " << level;
            EXPECT_EQ(edges.edge_buffer_byte_offset, (level == 0) ? level_0_offset : level_1_offset) << "level " << level;
            EXPECT_EQ(edges.edge_count, (level == 0) ? c_edges.size() : c_level_1_edges.size()) << "level " << level;
            EXPECT_EQ(edges.position_buffer, position_buffer) << "level " << level;
            EXPECT_EQ(edges.position_byte_offset, position.byte_offset) << "level " << level;
            EXPECT_EQ(edges.position_stride, position.element_size) << "level " << level;
        }
        const Content_wide_line_record& record = feed.records.front();
        EXPECT_EQ(record.first_level_edges, 0u);
        EXPECT_EQ(record.level_edge_count, 4u);
        EXPECT_EQ(record.edge_buffer_byte_offset, (lod_level == 0) ? level_0_offset : level_1_offset) << "lod level " << lod_level;
        EXPECT_EQ(record.position_buffer, position_buffer);
    }

    const erhe::dataformat::Format depth_format = find_depth32f_format();
    if (depth_format == erhe::dataformat::Format::format_undefined) {
        GTEST_SKIP() << "no pure 32-bit-float depth-renderable format available on this device";
    }
    // lod_level 3 clamps to the chain's level 3, which is the list's level 1.
    const Image pairs   = draw(*m_level_1_pairs_mesh, depth_format);
    const Image indexed = draw(*m_indexed_mesh,       depth_format, 3);
    expect_same_image(pairs.colors, pairs.depths, indexed.colors, indexed.depths, 100u);
}

} // namespace erhe::scene_renderer::test
