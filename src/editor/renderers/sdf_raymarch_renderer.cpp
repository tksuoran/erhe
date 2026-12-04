#include "renderers/sdf_raymarch_renderer.hpp"
#include "editor_log.hpp"

#include "erhe_graphics/blit_command_encoder.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/enums.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/ring_buffer.hpp"
#include "erhe_graphics/ring_buffer_range.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_file/file.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_sdf/sdf_function.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <optional>
#include <span>

namespace editor {

namespace {

[[nodiscard]] auto get_shader_path() -> std::filesystem::path
{
    return std::filesystem::path{"res"} / std::filesystem::path{"editor"} / std::filesystem::path{"shaders"};
}

constexpr erhe::dataformat::Format c_color_format    = erhe::dataformat::Format::format_8_vec4_unorm;
constexpr float                    c_half_fov_y       = 0.3f; // radians
// Region shown for an unbounded function (D4: Material Maker shapes fit the unit cube).
constexpr float                    c_unbounded_extent = 1.0f;

} // anonymous namespace

auto make_sdf_raymarch_input(const erhe::sdf::Sdf_function& function) -> std::shared_ptr<const Sdf_raymarch_input>
{
    std::shared_ptr<Sdf_raymarch_input> input = std::make_shared<Sdf_raymarch_input>();
    erhe::sdf::Sdf_glsl_emitter emitter;
    input->program = emitter.emit(function);

    const erhe::math::Aabb bounds = function.get_bounds();
    erhe::math::Aabb box = erhe::sdf::is_unbounded(bounds)
        ? erhe::math::Aabb{.min = glm::vec3{-c_unbounded_extent}, .max = glm::vec3{c_unbounded_extent}}
        : bounds;
    // A small margin keeps a surface off the box faces where the march starts.
    const float margin = (0.01f * glm::length(box.diagonal())) + 1.0e-3f;
    box = erhe::sdf::bounds_grown(box, margin);
    input->box = box;

    // The bounding sphere of the box (the per-sphere bound of D2).
    erhe::sdf::Sdf_scratch scratch;
    const glm::vec3        center = box.center();
    const float            radius = 0.5f * glm::length(box.diagonal());
    float                  lipschitz{erhe::sdf::sdf_infinity};
    function.get_lipschitz(std::span<const glm::vec3>{&center, 1}, std::span<const float>{&radius, 1}, std::span<float>{&lipschitz, 1}, scratch);
    input->step_scale = (std::isfinite(lipschitz) && (lipschitz > 0.0f)) ? (1.0f / lipschitz) : 1.0f;
    return input;
}

auto get_sdf_raymarch_status_text(const Sdf_raymarch_status status) -> const char*
{
    switch (status) {
        case Sdf_raymarch_status::pending:        return "Preview pending";
        case Sdf_raymarch_status::ready:          return "";
        case Sdf_raymarch_status::over_capacity:  return "Too many parameters for the preview";
        case Sdf_raymarch_status::compile_failed: return "Preview shader failed to compile";
        default:                                  return "";
    }
}

Sdf_raymarch_renderer::Sdf_raymarch_renderer(erhe::graphics::Device& device)
    : m_device{device}
    , m_parameters_block{
        device,
        erhe::graphics::Shader_resource::Block_create_info{
            .name          = erhe::sdf::c_sdf_glsl_parameter_block,
            .binding_point = static_cast<int>(parameters_binding_point),
            .type          = erhe::graphics::Shader_resource::Type::uniform_block
        }
    }
    , m_view_block{
        device,
        erhe::graphics::Shader_resource::Block_create_info{
            .name          = "sdf_host_view",
            .binding_point = static_cast<int>(view_binding_point),
            .type          = erhe::graphics::Shader_resource::Type::uniform_block
        }
    }
    , m_bind_group_layout{
        device,
        erhe::graphics::Bind_group_layout_create_info{
            .bindings = {
                { .binding_point = parameters_binding_point, .type = erhe::graphics::Binding_type::uniform_buffer, .stage_flags = erhe::graphics::Shader_stage_flags::fragment },
                { .binding_point = view_binding_point,       .type = erhe::graphics::Binding_type::uniform_buffer, .stage_flags = erhe::graphics::Shader_stage_flags::fragment }
            },
            .debug_label       = "Sdf_raymarch_renderer",
            .uses_texture_heap = false
        }
    }
    , m_fragment_outputs{erhe::graphics::Fragment_output{.name = "sdf_host_out_color", .type = erhe::graphics::Glsl_type::float_vec4, .location = 0}}
    , m_parameters_buffer{device, erhe::graphics::Buffer_target::uniform, "Sdf_raymarch_renderer parameters", parameters_binding_point}
    , m_view_buffer      {device, erhe::graphics::Buffer_target::uniform, "Sdf_raymarch_renderer view",       view_binding_point}
{
    // Read once; a Shader_stage takes a path or a source, and the emitted sdf_map has to precede this text.
    const std::filesystem::path fragment_path = get_shader_path() / std::filesystem::path{"sdf_raymarch.frag"};
    const std::optional<std::string> fragment_text = erhe::file::read("Sdf_raymarch_renderer", fragment_path);
    if (fragment_text.has_value()) {
        m_fragment_text = fragment_text.value();
    } else {
        log_graph_editor->error("Sdf_raymarch_renderer: could not read {}", fragment_path.string());
    }

    m_parameters_block.add_vec4(erhe::sdf::c_sdf_glsl_parameter_member, erhe::sdf::sdf_glsl_parameter_capacity);
    // std140: mat4 at 0, two vec4 at 64 and 80; 96 bytes.
    m_local_from_view_offset = m_view_block.add_mat4("local_from_view")->get_offset_in_parent();
    m_box_min_offset         = m_view_block.add_vec4("box_min_step"   )->get_offset_in_parent(); // w: step scale
    m_box_max_offset         = m_view_block.add_vec4("box_max_fov"    )->get_offset_in_parent(); // w: tan of half fov
}

Sdf_raymarch_renderer::~Sdf_raymarch_renderer() noexcept = default;

auto Sdf_raymarch_renderer::prepare(const Sdf_raymarch_input& input) -> Sdf_raymarch_status
{
    ERHE_PROFILE_FUNCTION();

    if (input.program.over_capacity) {
        return Sdf_raymarch_status::over_capacity;
    }
    const auto it = m_cache.find(input.program.source_hash);
    if (it != m_cache.end()) {
        return it->second.valid ? Sdf_raymarch_status::ready : Sdf_raymarch_status::compile_failed;
    }

    Compiled compiled{};
    const std::string fragment_source = input.program.source + m_fragment_text;
    erhe::graphics::Shader_stages_create_info create_info{
        .name                = "sdf_raymarch",
        .interface_blocks    = { &m_parameters_block, &m_view_block },
        .fragment_outputs    = &m_fragment_outputs,
        .no_vertex_input     = true,
        .shaders = {
            { erhe::graphics::Shader_type::vertex_shader, get_shader_path() / std::filesystem::path{"sdf_raymarch.vert"} },
            { erhe::graphics::Shader_type::fragment_shader, std::string_view{fragment_source} }
        },
        .extra_include_paths = { get_shader_path() },
        .bind_group_layout   = &m_bind_group_layout
    };
    erhe::graphics::Shader_stages_prototype prototype = erhe::graphics::build_shader_stages(m_device, std::move(create_info));
    if (!prototype.is_valid()) {
        log_graph_editor->warn("Sdf_raymarch_renderer: shader failed to compile (source hash {:016x})", input.program.source_hash);
        // The failure is cached too, so the same source is not compiled again.
        m_cache.emplace(input.program.source_hash, std::move(compiled));
        return Sdf_raymarch_status::compile_failed;
    }
    compiled.shader_stages = std::make_unique<erhe::graphics::Shader_stages>(m_device, std::move(prototype));

    erhe::graphics::Render_pipeline_create_info pipeline_create_info;
    pipeline_create_info.base.debug_label                       = erhe::utility::Debug_label{"Sdf_raymarch_renderer"};
    pipeline_create_info.base.input_assembly                    = erhe::graphics::Input_assembly_state::triangle;
    pipeline_create_info.base.rasterization                     = erhe::graphics::Rasterization_state::cull_mode_none;
    pipeline_create_info.base.depth_stencil.depth_test_enable   = false;
    pipeline_create_info.base.depth_stencil.depth_write_enable  = false;
    pipeline_create_info.base.depth_stencil.stencil_test_enable = false;
    pipeline_create_info.base.bind_group_layout                 = &m_bind_group_layout;
    pipeline_create_info.base.color_blend                       = &erhe::graphics::Color_blend_state::color_blend_disabled;
    pipeline_create_info.shader_stages                          = compiled.shader_stages.get();
    pipeline_create_info.vertex_input                           = nullptr;
    pipeline_create_info.color_attachment_count                 = 1;
    pipeline_create_info.color_attachment_formats[0]            = c_color_format;
    pipeline_create_info.sample_count                           = 1;
    compiled.pipeline = std::make_unique<erhe::graphics::Render_pipeline>(m_device, pipeline_create_info);
    compiled.valid    = compiled.pipeline->is_valid();
    if (!compiled.valid) {
        log_graph_editor->warn("Sdf_raymarch_renderer: render pipeline is not valid (source hash {:016x})", input.program.source_hash);
    }
    const bool valid = compiled.valid;
    m_cache.emplace(input.program.source_hash, std::move(compiled));
    return valid ? Sdf_raymarch_status::ready : Sdf_raymarch_status::compile_failed;
}

auto Sdf_raymarch_renderer::render(
    erhe::graphics::Command_buffer&                 command_buffer,
    const std::shared_ptr<erhe::graphics::Texture>& target,
    const Sdf_raymarch_input&                       input,
    const glm::quat&                                orientation
) -> bool
{
    ERHE_PROFILE_FUNCTION();

    if (!target || !command_buffer.is_recording() || input.program.over_capacity) {
        return false;
    }
    const auto it = m_cache.find(input.program.source_hash);
    if ((it == m_cache.end()) || !it->second.valid) {
        return false;
    }
    const Compiled& compiled = it->second;

    // Camera as in the mesh thumbnails (Brush_preview): from above-front, fitted to
    // the box's bounding sphere; the function turns by the node's orientation.
    const glm::vec3 center         = input.box.center();
    const float     radius         = std::max(0.5f * glm::length(input.box.diagonal()), 1.0e-4f);
    const float     distance       = radius / std::sin(c_half_fov_y);
    const glm::vec3 eye            = distance * glm::normalize(glm::vec3{0.0f, 4.0f, 8.0f});
    const glm::vec3 forward        = glm::normalize(-eye);
    const glm::vec3 right          = glm::normalize(glm::cross(forward, glm::vec3{0.0f, 1.0f, 0.0f}));
    const glm::vec3 up             = glm::cross(right, forward);
    const glm::mat4 world_from_view{
        glm::vec4{right,    0.0f},
        glm::vec4{up,       0.0f},
        glm::vec4{-forward, 0.0f},
        glm::vec4{eye,      1.0f}
    };
    const glm::mat4 local_from_world = glm::translate(glm::mat4{1.0f}, center) * glm::mat4_cast(glm::conjugate(orientation));
    const glm::mat4 local_from_view  = local_from_world * world_from_view;
    const glm::vec4 box_min_step{input.box.min, input.step_scale};
    const glm::vec4 box_max_fov {input.box.max, std::tan(c_half_fov_y)};

    const std::size_t parameter_bytes = m_parameters_block.get_size_bytes();
    const std::size_t view_bytes      = m_view_block.get_size_bytes();

    erhe::graphics::Ring_buffer_range parameters_range = m_parameters_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, parameter_bytes);
    {
        const std::span<std::byte> span       = parameters_range.get_span();
        const std::size_t          slot_bytes = std::min(input.program.parameter_slots.size() * sizeof(glm::vec4), parameter_bytes);
        std::memset(span.data(), 0, parameter_bytes);
        if (slot_bytes > 0) {
            std::memcpy(span.data(), input.program.parameter_slots.data(), slot_bytes);
        }
    }
    parameters_range.bytes_written(parameter_bytes);
    parameters_range.close();

    erhe::graphics::Ring_buffer_range view_range = m_view_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, view_bytes);
    {
        const std::span<std::byte> span = view_range.get_span();
        std::memset(span.data(), 0, view_bytes);
        std::memcpy(span.data() + m_local_from_view_offset, glm::value_ptr(local_from_view), sizeof(glm::mat4));
        std::memcpy(span.data() + m_box_min_offset,         glm::value_ptr(box_min_step),    sizeof(glm::vec4));
        std::memcpy(span.data() + m_box_max_offset,         glm::value_ptr(box_max_fov),     sizeof(glm::vec4));
    }
    view_range.bytes_written(view_bytes);
    view_range.close();

    const int width  = target->get_width();
    const int height = target->get_height();
    // A fresh target is still undefined; the pass expects shader_read_only_optimal.
    command_buffer.transition_texture_layout(*target, erhe::graphics::Image_layout::shader_read_only_optimal);

    erhe::graphics::Render_pass_descriptor descriptor{};
    descriptor.color_attachments[0].texture       = target.get();
    descriptor.color_attachments[0].clear_value   = std::array<double, 4>{0.0, 0.0, 0.0, 0.0};
    descriptor.color_attachments[0].load_action   = erhe::graphics::Load_action::Clear;
    descriptor.color_attachments[0].store_action  = erhe::graphics::Store_action::Store;
    descriptor.color_attachments[0].usage_before  = erhe::graphics::Image_usage_flag_bit_mask::sampled;
    descriptor.color_attachments[0].layout_before = erhe::graphics::Image_layout::shader_read_only_optimal;
    descriptor.color_attachments[0].usage_after   = erhe::graphics::Image_usage_flag_bit_mask::sampled;
    descriptor.color_attachments[0].layout_after  = erhe::graphics::Image_layout::shader_read_only_optimal;
    descriptor.render_target_width  = width;
    descriptor.render_target_height = height;
    descriptor.debug_label          = erhe::utility::Debug_label{"Sdf_raymarch_renderer"};

    {
        erhe::graphics::Render_pass              render_pass{m_device, descriptor};
        erhe::graphics::Render_command_encoder   encoder = m_device.make_render_command_encoder(command_buffer);
        const erhe::graphics::Scoped_render_pass scoped{render_pass, command_buffer};
        encoder.set_viewport_rect(0, 0, width, height);
        encoder.set_scissor_rect (0, 0, width, height);
        encoder.set_bind_group_layout(&m_bind_group_layout);
        encoder.set_render_pipeline(*compiled.pipeline);
        m_parameters_buffer.bind(encoder, parameters_range);
        m_view_buffer.bind(encoder, view_range);
        encoder.draw_primitives(erhe::graphics::Primitive_type::triangle, 0, 3);
    }
    parameters_range.release();
    view_range.release();

    {
        erhe::graphics::Blit_command_encoder blit_encoder = m_device.make_blit_command_encoder(command_buffer);
        blit_encoder.generate_mipmaps(target.get());
    }
    return true;
}

}
