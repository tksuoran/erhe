#include "erhe_renderer/debug_renderer.hpp"
#include "erhe_renderer/debug_renderer_bucket.hpp"
#include "erhe_renderer/primitive_renderer.hpp"

#include "erhe_file/program_directories.hpp"
#include "erhe_graphics/bind_group_layout.hpp"
#include "erhe_renderer/renderer_log.hpp"

#include "erhe_graphics/device.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/compute_command_encoder.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/scoped_debug_group.hpp"
#include "erhe_graphics/shader_monitor.hpp"
#include "erhe_graphics/shader_resource.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_math/viewport.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_utility/thread_roles.hpp"
#include "erhe_verify/verify.hpp"

namespace erhe::renderer {

Debug_renderer_program_interface::Debug_renderer_program_interface(
    erhe::graphics::Device& graphics_device,
    const int               view_count_arg
)
    : view_count{std::max(1, view_count_arg)}
    , fragment_outputs{
        erhe::graphics::Fragment_output{
            .name     = "out_color",
            .type     = erhe::graphics::Glsl_type::float_vec4,
            .location = 0
        }
    }
    , triangle_vertex_format{
        {
            0, // TODO
            {
                {erhe::dataformat::Format::format_32_vec4_float, erhe::dataformat::Vertex_attribute_usage::position},
                {erhe::dataformat::Format::format_32_vec4_float, erhe::dataformat::Vertex_attribute_usage::color},
                {erhe::dataformat::Format::format_32_vec4_float, erhe::dataformat::Vertex_attribute_usage::custom, 0}, // clipped line start (xy) and end (zw)
            }
        }
    }
    , line_vertex_format{
        {
            0,
            {
                {erhe::dataformat::Format::format_32_vec4_float, erhe::dataformat::Vertex_attribute_usage::position},
                {erhe::dataformat::Format::format_32_vec4_float, erhe::dataformat::Vertex_attribute_usage::color},
                // Optional per-vertex surface normal (xyz; w unused). Zero for
                // ordinary debug lines / triangles; set for surface-aligned
                // lines so the shaders can push them toward the viewer.
                {erhe::dataformat::Format::format_32_vec4_float, erhe::dataformat::Vertex_attribute_usage::normal},
            }
        }
    }
    // RGB blend factors use CONSTANT_COLOR rather than CONSTANT_ALPHA
    // because the Vulkan portability subset on MoltenVK rejects
    // CONSTANT_ALPHA / ONE_MINUS_CONSTANT_ALPHA in the color channel
    // (VUID-VkPipelineColorBlendAttachmentState-constantAlphaColorBlendFactors-04454).
    // Setting the blend constant's RGB equal to its alpha makes
    // CONSTANT_COLOR produce the same blend as CONSTANT_ALPHA would.
    , color_blend_visible{erhe::graphics::Color_blend_state::color_blend_premultiplied}
    , color_blend_hidden{
        .enabled  = true,
        .rgb      = {
            .equation_mode      = erhe::graphics::Blend_equation_mode::func_add,
            .source_factor      = erhe::graphics::Blending_factor::constant_color,
            .destination_factor = erhe::graphics::Blending_factor::one_minus_constant_color
        },
        .alpha    = {
            .equation_mode      = erhe::graphics::Blend_equation_mode::func_add,
            .source_factor      = erhe::graphics::Blending_factor::constant_alpha,
            .destination_factor = erhe::graphics::Blending_factor::one_minus_constant_alpha
        },
        .constant = { c_hidden_dim, c_hidden_dim, c_hidden_dim, c_hidden_dim },
    }
{
    // Line vertex struct defines the per-vertex data layout: position (xyz + width) and color.
    // Used as SSBO struct in compute path, and matches the vertex buffer layout in simple line path.
    line_vertex_struct = std::make_unique<erhe::graphics::Shader_resource>(graphics_device, "line_vertex");
    line_vertex_struct->add_vec4("position_0");
    line_vertex_struct->add_vec4("color_0");
    // Optional per-vertex surface normal (xyz; w unused). Zero = no bias.
    line_vertex_struct->add_vec4("normal_0");

    // View UBO layout:
    //   ViewCamera cameras[view_count];   // per-eye camera
    //   uint   view_count;                    // 1 single-view, N multiview
    //   uint   stride_per_view;               // triangle vertices per eye
    //   float  vp_y_sign;                     // coordinate convention
    //   float  _padding0;                     // pad to 16-byte boundary
    //
    // Per-eye data is grouped into cameras[] so a future multiview
    // compute shader can write one triangle slab per view in a single
    // dispatch and the multiview vertex shader can index its SSBO read
    // by gl_ViewIndex (Phase 2). In Phase 1, view_count is always 1 and
    // cameras[0] is the only entry actually consumed.
    view_camera_struct = std::make_unique<erhe::graphics::Shader_resource>(graphics_device, "DebugViewCamera");
    view_camera_clip_from_world_offset        = view_camera_struct->add_mat4("clip_from_world"       )->get_offset_in_parent();
    view_camera_viewport_offset               = view_camera_struct->add_vec4("viewport"              )->get_offset_in_parent();
    view_camera_fov_offset                    = view_camera_struct->add_vec4("fov"                   )->get_offset_in_parent();
    view_camera_view_position_in_world_offset = view_camera_struct->add_vec4("view_position_in_world")->get_offset_in_parent();
    // View::pixel_scale; the three pad words keep the struct a whole number of
    // 16-byte slots so the cameras[] array stride matches std140.
    view_camera_pixel_scale_offset            = view_camera_struct->add_float("pixel_scale"          )->get_offset_in_parent();
    view_camera_struct->add_float("_padding0");
    view_camera_struct->add_float("_padding1");
    view_camera_struct->add_float("_padding2");
    view_camera_clip_quads_offset             = view_camera_struct->add_mat4("clip_quads", View::max_clip_quad_count)->get_offset_in_parent();
    view_camera_stride                        = view_camera_struct->get_size_bytes();

    view_block = std::make_unique<erhe::graphics::Shader_resource>(
        graphics_device,
        "view",
        3,
        erhe::graphics::Shader_resource::Type::uniform_block
    );
    view_block->add_struct("cameras", view_camera_struct.get(), static_cast<std::size_t>(view_count));
    view_count_offset           = view_block->add_uint ("view_count"          )->get_offset_in_parent();
    stride_per_view_offset      = view_block->add_uint ("stride_per_view"     )->get_offset_in_parent();
    vp_y_sign_offset            = view_block->add_float("vp_y_sign"           )->get_offset_in_parent();
    // +1.0 forward depth, -1.0 reverse depth. Fills the first trailing vec4
    // slot (with view_count / stride_per_view / vp_y_sign) to 16 bytes.
    clip_depth_direction_offset = view_block->add_float("clip_depth_direction")->get_offset_in_parent();
    // Surface-line bias controls. Start a second trailing vec4; line_count and
    // one pad word fill it so the block stays std140 16-byte aligned.
    line_bias_margin_offset     = view_block->add_float("line_bias_margin"    )->get_offset_in_parent();
    window_to_ndc_scale_offset  = view_block->add_float("window_to_ndc_scale" )->get_offset_in_parent();
    // Line count of the dispatched draw, for the compute shader's tail guard.
    line_count_offset           = view_block->add_uint ("line_count"          )->get_offset_in_parent();
    hidden_dim_offset           = view_block->add_float("hidden_dim"          )->get_offset_in_parent();
    // Anti-aliasing controls; a third trailing vec4 with two pad words.
    fringe_offset               = view_block->add_float("fringe"              )->get_offset_in_parent();
    binary_edge_offset          = view_block->add_float("binary_edge"         )->get_offset_in_parent();
    view_block->add_float("_padding2");
    view_block->add_float("_padding3");

    const std::filesystem::path shader_path = erhe::file::get_resource_path("res/shaders");

    // Compute path (wide lines): SSBO line vertices -> compute shader -> SSBO triangle vertices -> render triangles
    {
        line_vertex_buffer_block = std::make_unique<erhe::graphics::Shader_resource>(
            graphics_device,
            erhe::graphics::Shader_resource::Block_create_info{
                .name          = "line_vertex_buffer",
                .binding_point = 0,
                .type          = erhe::graphics::Shader_resource::Type::shader_storage_block,
                .readonly      = true
            }
        );
        line_vertex_buffer_block->add_struct("vertices", line_vertex_struct.get(), erhe::graphics::Shader_resource::unsized_array);

        triangle_vertex_struct = std::make_unique<erhe::graphics::Shader_resource>(graphics_device, "triangle_vertex");
        triangle_vertex_buffer_block = std::make_unique<erhe::graphics::Shader_resource>(
            graphics_device,
            erhe::graphics::Shader_resource::Block_create_info{
                .name          = "triangle_vertex_buffer",
                .binding_point = 1,
                .type          = erhe::graphics::Shader_resource::Type::shader_storage_block,
                .writeonly     = true
            }
        );
        add_vertex_stream(
            triangle_vertex_format.streams.front(),
            *triangle_vertex_struct.get(),
            *triangle_vertex_buffer_block.get()
        );

        // Read-only sibling of triangle_vertex_buffer_block, mapped to
        // the same descriptor binding (1) but declared readonly so the
        // multiview vertex shader can declare it without colliding with
        // the compute side's writeonly declaration. See
        // content_wide_line_renderer for the same pattern.
        triangle_vertex_buffer_read_block = std::make_unique<erhe::graphics::Shader_resource>(
            graphics_device,
            erhe::graphics::Shader_resource::Block_create_info{
                .name          = "triangle_vertex_buffer",
                .binding_point = 1,
                .type          = erhe::graphics::Shader_resource::Type::shader_storage_block,
                .readonly      = true
            }
        );
        triangle_vertex_buffer_read_block->add_struct(
            "vertices",
            triangle_vertex_struct.get(),
            erhe::graphics::Shader_resource::unsized_array
        );

        // Compute-pass layout: line_vertex/triangle_vertex are read/written
        // only by compute_before_line.comp; view is also read by the direct
        // path's line_simple.{vert,frag}, which shares this layout.
        {
            erhe::graphics::Bind_group_layout_create_info layout_info{
                .debug_label       = "Debug renderer",
                .uses_texture_heap = false
            };
            layout_info.bindings.push_back({.binding_point = line_vertex_buffer_block->get_binding_point(), .type = erhe::graphics::Binding_type::storage_buffer, .stage_flags = erhe::graphics::Shader_stage_flags::compute});
            layout_info.bindings.push_back({.binding_point = triangle_vertex_buffer_block->get_binding_point(), .type = erhe::graphics::Binding_type::storage_buffer, .stage_flags = erhe::graphics::Shader_stage_flags::compute});
            layout_info.bindings.push_back({
                .binding_point = view_block->get_binding_point(),
                .type = (view_block->get_type() == erhe::graphics::Shader_resource::Type::shader_storage_block)
                    ? erhe::graphics::Binding_type::storage_buffer
                    : erhe::graphics::Binding_type::uniform_buffer,
                .stage_flags = erhe::graphics::Shader_stage_flags::compute | erhe::graphics::Shader_stage_flags::vertex | erhe::graphics::Shader_stage_flags::fragment
            });
            bind_group_layout = std::make_unique<erhe::graphics::Bind_group_layout>(graphics_device, layout_info);
        }

        graphics_bind_group_layout = std::make_unique<erhe::graphics::Bind_group_layout>(
            graphics_device,
            erhe::graphics::Bind_group_layout_create_info{
                .bindings = {
                    // Graphics path: line_after_compute.vert pulls triangle_vertex;
                    // .vert + .frag read view.
                    {.binding_point = triangle_vertex_buffer_block->get_binding_point(), .type = erhe::graphics::Binding_type::storage_buffer, .stage_flags = erhe::graphics::Shader_stage_flags::vertex},
                    {.binding_point = view_block->get_binding_point(),
                        .type = (view_block->get_type() == erhe::graphics::Shader_resource::Type::shader_storage_block)
                            ? erhe::graphics::Binding_type::storage_buffer
                            : erhe::graphics::Binding_type::uniform_buffer,
                        .stage_flags = erhe::graphics::Shader_stage_flags::vertex | erhe::graphics::Shader_stage_flags::fragment},
                },
                .debug_label       = "Debug renderer graphics",
                .uses_texture_heap = false
            }
        );

        using namespace erhe::graphics;
        // Compute shader
        {
            const std::filesystem::path comp_path = shader_path / std::filesystem::path{"compute_before_line.comp"};
            Shader_stages_create_info create_info{
                .name              = "compute_before_line",
                .struct_types      = { line_vertex_struct.get(), triangle_vertex_struct.get(), view_camera_struct.get() },
                .interface_blocks  = { line_vertex_buffer_block.get(), triangle_vertex_buffer_block.get(), view_block.get() },
                .vertex_format     = nullptr,
                .shaders           = { { Shader_type::compute_shader, comp_path }, },
                .bind_group_layout = bind_group_layout.get(),
            };

            Shader_stages_prototype prototype = build_shader_stages(graphics_device, create_info);
            if (prototype.is_valid()) {
                compute_shader_stages = std::make_unique<Shader_stages>(graphics_device, std::move(prototype));
                graphics_device.get_shader_monitor().add(create_info, compute_shader_stages.get());
            } else {
                log_startup->error("Unable to load compute_before_line shader - check working directory '{}'", std::filesystem::current_path().string());
            }
        }
        // Triangle rendering shaders (read triangle vertices produced by the
        // compute shader). Variants of line_after_compute.{vert,frag}:
        // {visible, hidden} x {core, fringe} x {single view, multiview, multiview
        // clipped by quads (ERHE_CLIP_BY_QUADS)}. All
        // read pre-transformed triangles from the triangle SSBO and the
        // per-eye viewport from the view UBO; they differ only in the defines
        // (ERHE_DEBUG_LINE_HIDDEN scales the output by view.hidden_dim;
        // ERHE_DEBUG_LINE_FRINGE keeps the partial-coverage fragments instead
        // of the fully covered ones; ERHE_MULTIVIEW resolves c_view_index to
        // gl_ViewIndex vs 0u) and the multiview render pass's viewMask on the
        // pipeline. The bind group layout and bindings are identical. The
        // multiview variants are built only when view_count >= 2 (which
        // implies the device exposes multiview); single-view callers never
        // invoke them.
        //
        // The compute side does NOT need a multiview-specific variant:
        // compute_before_line.comp's main() always loops `for (v <
        // view.view_count)` and indexes view.cameras[v], so a single
        // compiled compute program serves both paths -- the C++ side
        // just writes the right view_count at runtime.
        {
            class Graphics_variant
            {
            public:
                const char* name;
                bool        hidden;
                bool        fringe;
                bool        multiview;
                bool        clip_by_quads{false};
            };
            const Graphics_variant variants[12] = {
                { "line_after_compute",                         false, false, false },
                { "line_after_compute_fringe",                  false, true,  false },
                { "line_after_compute_hidden",                  true,  false, false },
                { "line_after_compute_hidden_fringe",           true,  true,  false },
                { "line_after_compute_multiview",               false, false, true  },
                { "line_after_compute_fringe_multiview",        false, true,  true  },
                { "line_after_compute_hidden_multiview",        true,  false, true  },
                { "line_after_compute_hidden_fringe_multiview", true,  true,  true  },
                { "line_after_compute_multiview_clip",               false, false, true, true },
                { "line_after_compute_fringe_multiview_clip",        false, true,  true, true },
                { "line_after_compute_hidden_multiview_clip",        true,  false, true, true },
                { "line_after_compute_hidden_fringe_multiview_clip", true,  true,  true, true }
            };
            const std::filesystem::path vert_path = shader_path / std::filesystem::path{"line_after_compute.vert"};
            const std::filesystem::path frag_path = shader_path / std::filesystem::path{"line_after_compute.frag"};
            for (const Graphics_variant& variant : variants) {
                if (variant.multiview && (view_count < 2)) {
                    continue;
                }
                Shader_stages_create_info create_info{
                    .name             = variant.name,
                    .struct_types     = { triangle_vertex_struct.get(), view_camera_struct.get() },
                    .interface_blocks = { triangle_vertex_buffer_read_block.get(), view_block.get() },
                    .fragment_outputs = &fragment_outputs,
                    .no_vertex_input  = true, // reads the triangle SSBO, not the input assembler
                    .shaders = {
                        { Shader_type::vertex_shader,   vert_path },
                        { Shader_type::fragment_shader, frag_path }
                    },
                    .bind_group_layout = graphics_bind_group_layout.get(),
                };
                if (variant.hidden) {
                    create_info.defines.push_back({"ERHE_DEBUG_LINE_HIDDEN", "1"});
                }
                if (variant.fringe) {
                    create_info.defines.push_back({"ERHE_DEBUG_LINE_FRINGE", "1"});
                }
                if (variant.multiview) {
                    create_info.view_count = view_count;
                }
                if (variant.clip_by_quads) {
                    create_info.defines.push_back({"ERHE_CLIP_BY_QUADS", "1"});
                }
                std::unique_ptr<erhe::graphics::Shader_stages>& target =
                    line_shader_stage_variants[variant.hidden ? 1 : 0][variant.fringe ? 1 : 0][variant.clip_by_quads ? 2 : (variant.multiview ? 1 : 0)];

                Shader_stages_prototype prototype = build_shader_stages(graphics_device, create_info);
                if (prototype.is_valid()) {
                    target = std::make_unique<Shader_stages>(graphics_device, std::move(prototype));
                    graphics_device.get_shader_monitor().add(create_info, target.get());
                } else {
                    log_startup->error("Unable to load {} shader - check working directory '{}'", variant.name, std::filesystem::current_path().string());
                }
            }
        }
    }

    // Direct-path shader: triangle / thin-line buckets render their
    // vertex buffer directly (no wide-line expansion, so no compute involved).
    {
        using namespace erhe::graphics;

        const std::filesystem::path vert_path = shader_path / std::filesystem::path{"line_simple.vert"};
        const std::filesystem::path frag_path = shader_path / std::filesystem::path{"line_simple.frag"};
        Shader_stages_create_info create_info{
            .name             = "line_simple",
            .struct_types     = { view_camera_struct.get() },
            .interface_blocks = { view_block.get() },
            .fragment_outputs = &fragment_outputs,
            .vertex_format    = &line_vertex_format,
            .shaders = {
                { Shader_type::vertex_shader,   vert_path },
                { Shader_type::fragment_shader, frag_path }
            },
            .bind_group_layout = bind_group_layout.get(),
        };

        Shader_stages_prototype prototype = build_shader_stages(graphics_device, create_info);
        if (prototype.is_valid()) {
            line_shader_stages = std::make_unique<Shader_stages>(graphics_device, std::move(prototype));
            graphics_device.get_shader_monitor().add(create_info, line_shader_stages.get());
        } else {
            log_startup->error("Unable to load line_simple shader - check working directory '{}'", std::filesystem::current_path().string());
        }

        // Multiview variant for the direct path (triangle / thin-line
        // buckets in the headset pass). Same sources; ERHE_MULTIVIEW makes
        // c_view_index resolve to gl_ViewIndex, so the vertex shader picks
        // the per-eye camera while the shared world-space vertex buffer is
        // drawn once into the layered render pass.
        if (view_count >= 2) {
            Shader_stages_create_info multiview_create_info = create_info;
            multiview_create_info.name       = "line_simple_multiview";
            multiview_create_info.view_count = view_count;

            Shader_stages_prototype multiview_prototype = build_shader_stages(graphics_device, multiview_create_info);
            if (multiview_prototype.is_valid()) {
                multiview_line_shader_stages = std::make_unique<Shader_stages>(graphics_device, std::move(multiview_prototype));
                graphics_device.get_shader_monitor().add(multiview_create_info, multiview_line_shader_stages.get());
            } else {
                log_startup->error("Unable to load multiview line_simple shader");
            }

            Shader_stages_create_info clip_create_info = multiview_create_info;
            clip_create_info.name = "line_simple_multiview_clip";
            clip_create_info.defines.push_back({"ERHE_CLIP_BY_QUADS", "1"});

            Shader_stages_prototype clip_prototype = build_shader_stages(graphics_device, clip_create_info);
            if (clip_prototype.is_valid()) {
                multiview_clip_line_shader_stages = std::make_unique<Shader_stages>(graphics_device, std::move(clip_prototype));
                graphics_device.get_shader_monitor().add(clip_create_info, multiview_clip_line_shader_stages.get());
            } else {
                log_startup->error("Unable to load multiview clip line_simple shader");
            }
        }
    }
}

Debug_renderer::Debug_renderer(erhe::graphics::Device& graphics_device, const int view_count)
    : m_graphics_device   {graphics_device}
    , m_program_interface {graphics_device, view_count}
    , m_line_vertex_input{
        graphics_device,
        erhe::graphics::Vertex_input_state_data::make(m_program_interface.line_vertex_format)
    }
    , m_empty_vertex_input{graphics_device, erhe::graphics::Vertex_input_state_data{}}
    , m_lines_to_triangles_compute_pipeline{
        graphics_device,
        erhe::graphics::Compute_pipeline_data{
            .name              = "compute_before_line",
            .shader_stages     = m_program_interface.compute_shader_stages.get(),
            .bind_group_layout = m_program_interface.bind_group_layout.get()
        }
    }
    , m_frames{graphics_device.get_number_of_frames_in_flight()}
{
    ERHE_VERIFY(!m_frames.empty());
}

Debug_renderer::~Debug_renderer() noexcept
{
}

auto Debug_renderer::get_recording_frame() -> Frame&
{
    const uint64_t frame_index = m_graphics_device.get_frame_index();
    Frame&         frame       = m_frames[frame_index % m_frames.size()];
    if (frame.frame_index != frame_index) {
        // First begin_frame() of this device frame: the frame that used the
        // entry before has released its slots (release_frames()). The live
        // settings are copied for the frame's draws.
        ERHE_VERIFY(frame.frame_slot_count == 0);
        frame.frame_index      = frame_index;
        frame.line_bias_margin = m_line_bias_margin;
        frame.anti_aliasing    = m_anti_aliasing;
    }
    return frame;
}

auto Debug_renderer::get_line_bias_margin() const -> float
{
    return get_frame().line_bias_margin;
}

auto Debug_renderer::get_anti_aliasing() const -> Anti_aliasing
{
    return get_frame().anti_aliasing;
}

auto Debug_renderer::get_frame() -> Frame&
{
    const uint64_t frame_index = m_graphics_device.get_frame_index();
    Frame&         frame       = m_frames[frame_index % m_frames.size()];
    ERHE_VERIFY(frame.frame_index == frame_index);
    return frame;
}

auto Debug_renderer::get_frame() const -> const Frame&
{
    const uint64_t frame_index = m_graphics_device.get_frame_index();
    const Frame&   frame       = m_frames[frame_index % m_frames.size()];
    ERHE_VERIFY(frame.frame_index == frame_index);
    return frame;
}

auto Debug_renderer::get_bucket_count() const -> std::size_t
{
    const std::lock_guard<std::mutex> lock{m_buckets_mutex};
    return m_buckets.size();
}

auto Debug_renderer::get_frame_slot() const -> std::size_t
{
    return get_frame().frame_slot;
}

void Debug_renderer::push_view(const View& view)
{
    Frame& frame = get_frame();
    frame.view_stack.push(view);
    frame.view = frame.view_stack.top();
}

void Debug_renderer::pop_view()
{
    Frame& frame = get_frame();
    frame.view_stack.pop();
    if (!frame.view_stack.empty()) {
        frame.view = frame.view_stack.top();
    } else {
        frame.view.clip_from_world = glm::mat4{1.0f};
        frame.view.fov_sides       = glm::vec4{-1.0f, 1.0f, 1.0f, -1.0f};
    }
}

auto Debug_renderer::get_view() const -> const View&
{
    return get_frame().view;
}

auto Debug_renderer::is_multiview_active() const -> bool
{
    return get_frame().multiview_views.size() >= 2;
}

auto Debug_renderer::get_multiview_views() const -> std::span<const View>
{
    return get_frame().multiview_views;
}

auto Debug_renderer::get(const Debug_renderer_config& config) -> Primitive_renderer
{
    // Records into the slot the last begin_frame() of this device frame
    // opened.
    Frame& frame = get_frame();
    ERHE_VERIFY(frame.frame_slot_count > 0);
    auto start_active_view = [&](Debug_renderer_bucket& bucket) {
        if (frame.multiview_views.size() >= 2) {
            bucket.start_view(std::span<const View>{frame.multiview_views}, frame.frame_index, frame.frame_slot);
        } else {
            bucket.start_view(std::span<const View>{&frame.view, 1}, frame.frame_index, frame.frame_slot);
        }
    };
    Debug_renderer_bucket* found_bucket = nullptr;
    {
        const std::lock_guard<std::mutex> lock{m_buckets_mutex};
        for (Debug_renderer_bucket& bucket : m_buckets) {
            if (bucket.match(config)) {
                found_bucket = &bucket;
                break;
            }
        }
        if (found_bucket == nullptr) {
            found_bucket = &m_buckets.emplace_back(m_graphics_device, *this, config);
        }
    }
    start_active_view(*found_bucket);
    return Primitive_renderer{*this, *found_bucket, frame.frame_index};
}

static constexpr std::string_view c_line_renderer_render{"Debug_renderer::render()"};

auto Debug_renderer::view_from_camera(
    const erhe::scene::Camera&                camera,
    const erhe::math::Viewport                viewport,
    const float                               pixel_scale,
    const erhe::math::Coordinate_conventions& conventions
) -> View
{
    const erhe::scene::Node* camera_node = &camera;
    ERHE_VERIFY(camera_node != nullptr);

    const erhe::scene::Camera_projection_transforms projection_transforms = camera.projection_transforms(viewport, true, erhe::math::Depth_range::zero_to_one, conventions);
    const glm::mat4                                 clip_from_world       = projection_transforms.clip_from_world.get_matrix();
    const erhe::scene::Projection::Fov_sides        fov_sides             = camera.projection()->get_fov_sides(viewport);
    const glm::mat4                                 world_from_node       = camera_node->world_from_node();
    const glm::vec4                                 view_position_in_world{world_from_node[3]};

    return View{
        .clip_from_world = clip_from_world,
        .viewport        = glm::vec4{
            static_cast<float>(viewport.x),
            static_cast<float>(viewport.y),
            static_cast<float>(viewport.width),
            static_cast<float>(viewport.height)
        },
        .fov_sides = glm::vec4{
            fov_sides.left,
            fov_sides.right,
            fov_sides.up,
            fov_sides.down
        },
        .view_position_in_world = view_position_in_world,
        .pixel_scale            = pixel_scale
    };
}

auto Debug_renderer::begin_frame(
    const erhe::math::Viewport viewport,
    std::span<const View>      views
) -> std::size_t
{
    ERHE_PROFILE_FUNCTION();

    // Slot ids count from 0 in each device frame (after release_frames()).
    Frame& frame = get_recording_frame();
    frame.frame_slot = frame.frame_slot_count;
    ++frame.frame_slot_count;

    // No Scoped_debug_group here: this path only sets up CPU-side view
    // state (per-eye Views, view stack); no GPU commands are recorded.
    // The bracketing belongs around Debug_renderer::compute /
    // Debug_renderer::render which actually issue work.

    ERHE_VERIFY(!views.empty());
    ERHE_VERIFY(static_cast<int>(views.size()) == m_program_interface.view_count);

    // Reset both single-view and multiview state.
    for (size_t i = 0, end = frame.view_stack.size(); i < end; ++i) {
        frame.view_stack.pop();
    }

    // Push a representative single-view View (views[0]) so legacy
    // single-camera Tool / Renderable submissions still work; the
    // multiview UBO write path uses the frame's multiview_views directly. The
    // shared (x, y, w, h) viewport rect goes into View::viewport so the
    // single-view fallback keeps the swapchain extent.
    View representative = views[0];
    representative.viewport = glm::vec4{
        static_cast<float>(viewport.x),
        static_cast<float>(viewport.y),
        static_cast<float>(viewport.width),
        static_cast<float>(viewport.height)
    };
    frame.view_stack.push(representative);
    frame.view = representative;

    frame.multiview_views.assign(views.begin(), views.end());
    // Multiview views share (x, y, w, h) with the swapchain, but each
    // View carries its own clip_from_world, fov, and
    // view_position_in_world. Force the shared viewport so the bucket
    // does not pick up whatever the caller left in views[k].viewport.
    for (View& v : frame.multiview_views) {
        v.viewport = representative.viewport;
    }
    return frame.frame_slot;
}

void Debug_renderer::set_slot_views(const std::size_t frame_slot, const std::span<const View> views)
{
    const Frame& frame = get_frame();
    ERHE_VERIFY(frame_slot < frame.frame_slot_count);
    ERHE_VERIFY(static_cast<int>(views.size()) == m_program_interface.view_count);
    const std::size_t bucket_count = get_bucket_count();
    for (std::size_t i = 0; i < bucket_count; ++i) {
        m_buckets[i].set_slot_views(views, frame.frame_index, frame_slot);
    }
}

void Debug_renderer::compute(erhe::graphics::Compute_command_encoder& command_encoder)
{
    erhe::utility::Thread_roles::assert_render_thread();
    erhe::utility::Thread_roles::assert_frame_phase(erhe::utility::Frame_phase::r_render);

    command_encoder.set_bind_group_layout(m_program_interface.bind_group_layout.get());
    command_encoder.set_compute_pipeline(m_lines_to_triangles_compute_pipeline);

    // The calling role's device frame; a bucket created after the count was
    // taken holds no draws of this frame.
    const uint64_t    frame_index  = m_graphics_device.get_frame_index();
    const std::size_t bucket_count = get_bucket_count();
    for (std::size_t i = 0; i < bucket_count; ++i) {
        m_buckets[i].dispatch_compute(command_encoder, frame_index);
    }

    // Note: the compute->vertex-attribute memory barrier that pairs
    // with these dispatches is emitted by the caller AFTER the compute
    // encoder scope ends. memory_barrier() inside compute() would be
    // illegal on Metal (cb cannot be split while a compute encoder is
    // open) and unnecessary on Vulkan (the call must happen between
    // encoders, not within one).
}

void Debug_renderer::render(
    erhe::graphics::Render_command_encoder& encoder,
    const erhe::graphics::Render_pass&      render_pass,
    const erhe::math::Viewport              viewport,
    const bool                              multiview,
    const std::size_t                       frame_slot
)
{
    ERHE_PROFILE_FUNCTION();
    erhe::utility::Thread_roles::assert_render_thread();
    erhe::utility::Thread_roles::assert_frame_phase(erhe::utility::Frame_phase::r_render);

    erhe::graphics::Scoped_debug_group scoped_debug_group{
        encoder.get_command_buffer(),
        "Debug_renderer::render()"
    };

    // The slot was opened by a begin_frame() of this device frame.
    const Frame& frame = get_frame();
    ERHE_VERIFY(frame_slot < frame.frame_slot_count);
    const uint64_t    frame_index  = frame.frame_index;
    const std::size_t bucket_count = get_bucket_count();

    encoder.set_viewport_rect(viewport.x, viewport.y, viewport.width, viewport.height);

    // Note: the compute->vertex-attribute memory barrier is emitted by
    // Debug_renderer::compute() after the last dispatch, before any
    // render pass begins. Emitting it here would be inside the active
    // render pass and therefore invalid on Vulkan. The two draw loops
    // below only read the triangle vertex buffer, so no draw->draw
    // barrier is needed between them.

    // Visible before hidden: within a bucket the stencil makes the FIRST
    // fragment win each pixel, and at any pixel a visible fragment (depth <
    // scene surface) is always nearer than a hidden one (depth >= surface).
    // Drawing hidden first would let a far occluded piece claim pixels over
    // a near visible piece of the same bucket wherever a content surface
    // cuts between them. Bucket-vs-bucket layering is unaffected: that is
    // ordered by stencil reference, not by pass order.

    // Draw visible
    for (std::size_t i = 0; i < bucket_count; ++i) {
        m_buckets[i].render(encoder, render_pass, false, true, multiview, frame_index, frame_slot);
    }

    // Draw hidden
    for (std::size_t i = 0; i < bucket_count; ++i) {
        m_buckets[i].render(encoder, render_pass, true, false, multiview, frame_index, frame_slot);
    }
}

void Debug_renderer::release_frames()
{
    ERHE_PROFILE_FUNCTION();
    erhe::utility::Thread_roles::assert_render_thread();
    erhe::utility::Thread_roles::assert_frame_phase(erhe::utility::Frame_phase::r_render);

    // Releases the calling role's device frame. A frame no begin_frame()
    // recorded into has nothing to release.
    const uint64_t frame_index = m_graphics_device.get_frame_index();
    Frame&         frame       = m_frames[frame_index % m_frames.size()];
    if (frame.frame_index != frame_index) {
        ERHE_VERIFY(frame.frame_slot_count == 0); // the entry's earlier frame was released
        return;
    }
    const std::size_t bucket_count = get_bucket_count();
    for (std::size_t i = 0; i < bucket_count; ++i) {
        m_buckets[i].release_buffers(frame_index);
    }
    frame.multiview_views.clear();
    frame.frame_slot       = 0;
    frame.frame_slot_count = 0;
}

} // namespace erhe::renderer
