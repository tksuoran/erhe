#include "texture_graph/texture_renderer.hpp"
#include "editor_log.hpp"

#include "erhe_graphics/bind_group_layout.hpp"
#include "erhe_graphics/blit_command_encoder.hpp"
#include "erhe_graphics/buffer.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/enums.hpp"
#include "erhe_graphics/fragment_output.hpp"
#include "erhe_graphics/fragment_outputs.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/sampler.hpp"
#include "erhe_graphics/shader_resource.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/texture.hpp"

#include "erhe_texgen/shader_code.hpp"
#include "erhe_math/math_util.hpp"

#include <fmt/format.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <functional>
#include <span>

namespace editor {

namespace {

// Fullscreen-triangle vertex shader emitting a [0,1] v_uv varying, matching
// erhe::texgen's uv_source_expression "v_uv".
//
// The uv derivation must follow the device's texture-origin convention, like
// all application code (see the Y_SIGN note in erhe::graphics test_topology):
// which NDC y ends up in framebuffer row 0 differs per backend. With a
// bottom_left origin (OpenGL) row 0 is NDC y = -1; with top_left (Vulkan,
// Metal) it is NDC y = +1, because the Vulkan backend sets a negative-height
// viewport to match the GL convention and Metal's transform is (1 - y_ndc).
//
// Taking uv straight from the NDC position - as this did - hardcodes the
// bottom_left case. On Vulkan and Metal every composed texture was therefore
// stored vertically mirrored against its own shader uv space: row 0 held the
// uv.y = 1 row, so node previews and PNG exports came out upside down (an
// erhe-composed image disagreed with Material Maker, whose GLSL these nodes are
// ported from, about which way is up). The sign restores "row 0 is uv.y = 0" on
// every backend.
//
// Note the Buffer path was NOT affected: a buffer render and the downstream
// sample of it shared the same flipped mapping, so it round-tripped
// consistently before this change and still does after it (measured, both
// ways - the obvious "a buffer must have mirrored the image too" guess is
// wrong).
[[nodiscard]] auto make_vertex_source(const erhe::graphics::Device& device) -> std::string
{
    const bool top_left =
        (device.get_info().coordinate_conventions.texture_origin == erhe::math::Texture_origin::top_left);
    const char* const v_sign = top_left ? "-1.0" : "1.0";
    return
        std::string{
            "layout(location = 0) out vec2 v_uv;\n"
            "void main()\n"
            "{\n"
            "    vec2 positions[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));\n"
            "    vec2 p = positions[gl_VertexID];\n"
            "    gl_Position = vec4(p, 0.0, 1.0);\n"
            "    v_uv = (vec2(p.x, p.y * "
        } + v_sign + ") * 0.5) + vec2(0.5);\n"
        "}\n";
}

// The assembled fragment body reads the "v_uv" varying; erhe injects only
// fragment outputs, so the input declaration is prepended to the body.
constexpr const char* c_fragment_varying = "layout(location = 0) in vec2 v_uv;\n";

// The program's UBO block and sampler layout come from the lists, so equal
// text with other lists (unreferenced uniforms in another order) is another program.
[[nodiscard]] auto program_key(
    const std::string&                                fragment_body,
    const std::vector<erhe::texgen::Uniform>&         uniforms,
    const std::vector<erhe::texgen::Sampler_binding>& sampler_decls
) -> std::size_t
{
    std::size_t hash = std::hash<std::string>{}(fragment_body);
    const auto combine = [&hash](const std::size_t value) {
        hash ^= value + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2);
    };
    for (const erhe::texgen::Uniform& uniform : uniforms) {
        combine(std::hash<std::string>{}(uniform.name));
        combine(static_cast<std::size_t>(uniform.kind));
    }
    for (const erhe::texgen::Sampler_binding& sampler : sampler_decls) {
        combine(std::hash<std::string>{}(sampler.name));
        combine(static_cast<std::size_t>(sampler.binding));
    }
    return hash;
}

[[nodiscard]] auto format_index(const Texture_target_format format) -> std::size_t
{
    return static_cast<std::size_t>(format);
}

[[nodiscard]] auto sampler_index(const Texture_target_filter filter, const Texture_target_mipmap mipmap) -> std::size_t
{
    return (static_cast<std::size_t>(filter) * 2u) + static_cast<std::size_t>(mipmap);
}

} // namespace

auto to_dataformat(const Texture_target_format format) -> erhe::dataformat::Format
{
    switch (format) {
        case Texture_target_format::unorm8:  return erhe::dataformat::Format::format_8_vec4_unorm;
        case Texture_target_format::float16: return erhe::dataformat::Format::format_16_vec4_float;
        case Texture_target_format::float32: return erhe::dataformat::Format::format_32_vec4_float;
        default:                             return erhe::dataformat::Format::format_8_vec4_unorm;
    }
}

Texture_renderer::Texture_renderer(erhe::graphics::Device& device)
    : m_device       {device}
    , m_vertex_source{make_vertex_source(device)}
{
    m_empty_layout = std::make_unique<erhe::graphics::Bind_group_layout>(
        device,
        erhe::graphics::Bind_group_layout_create_info{
            .bindings          = {},
            .debug_label       = erhe::utility::Debug_label{"texture graph empty layout"},
            .uses_texture_heap = false
        }
    );
    m_ubo_layout = std::make_unique<erhe::graphics::Bind_group_layout>(
        device,
        erhe::graphics::Bind_group_layout_create_info{
            .bindings = {
                erhe::graphics::Bind_group_layout_binding{
                    .binding_point = 0u,
                    .type          = erhe::graphics::Binding_type::uniform_buffer,
                    .stage_flags   = erhe::graphics::Shader_stage_flags::fragment
                }
            },
            .debug_label       = erhe::utility::Debug_label{"texture graph ubo layout"},
            .uses_texture_heap = false
        }
    );
    m_fragment_outputs = std::make_unique<erhe::graphics::Fragment_outputs>(
        std::initializer_list<erhe::graphics::Fragment_output>{
            erhe::graphics::Fragment_output{ .name = "out_color", .type = erhe::graphics::Glsl_type::float_vec4, .location = 0 }
        }
    );
    for (const Texture_target_filter filter : {Texture_target_filter::nearest, Texture_target_filter::linear}) {
        for (const Texture_target_mipmap mipmap : {Texture_target_mipmap::none, Texture_target_mipmap::generated}) {
            const erhe::graphics::Filter graphics_filter =
                (filter == Texture_target_filter::linear) ? erhe::graphics::Filter::linear : erhe::graphics::Filter::nearest;
            const erhe::graphics::Sampler_mipmap_mode mipmap_mode =
                (mipmap == Texture_target_mipmap::none)
                    ? erhe::graphics::Sampler_mipmap_mode::not_mipmapped
                    : ((filter == Texture_target_filter::linear) ? erhe::graphics::Sampler_mipmap_mode::linear : erhe::graphics::Sampler_mipmap_mode::nearest);
            m_samplers[sampler_index(filter, mipmap)] = std::make_unique<erhe::graphics::Sampler>(
                device,
                erhe::graphics::Sampler_create_info{
                    .min_filter   = graphics_filter,
                    .mag_filter   = graphics_filter,
                    .mipmap_mode  = mipmap_mode,
                    .address_mode = { erhe::graphics::Sampler_address_mode::repeat, erhe::graphics::Sampler_address_mode::repeat, erhe::graphics::Sampler_address_mode::repeat },
                    .debug_label  = erhe::utility::Debug_label{"texture graph sampler"}
                }
            );
        }
    }
    for (std::size_t i = 0; i < texture_target_format_count; ++i) {
        const erhe::graphics::Format_properties properties = device.get_format_properties(to_dataformat(static_cast<Texture_target_format>(i)));
        m_format_renderable[i] = properties.supported && properties.color_renderable;
        m_format_filterable[i] = properties.supported && properties.filter;
    }
}

Texture_renderer::~Texture_renderer() noexcept = default;

auto Texture_renderer::color_format() -> erhe::dataformat::Format
{
    return erhe::dataformat::Format::format_8_vec4_unorm;
}

void Texture_renderer::begin_frame()
{
    m_current_slot = static_cast<std::size_t>(m_device.get_frame_index() % s_frame_ring);
    m_ubo_ring[m_current_slot].clear(); // keep capacity - no steady-state allocation
}

auto Texture_renderer::resolve_target_options(const Texture_target_options& options) const -> Texture_target_options
{
    Texture_target_options resolved = options;
    if (!m_format_renderable[format_index(resolved.format)]) {
        resolved.format = Texture_target_format::unorm8;
    }
    if (!m_format_filterable[format_index(resolved.format)]) {
        resolved.filter = Texture_target_filter::nearest;
        resolved.mipmap = Texture_target_mipmap::none; // mip generation blits with linear filtering
    }
    return resolved;
}

auto Texture_renderer::make_target(const int width, const int height, const Texture_target_options& options) -> std::shared_ptr<erhe::graphics::Texture>
{
    const bool use_mipmaps = (options.mipmap == Texture_target_mipmap::generated);
    uint64_t usage_mask =
        erhe::graphics::Image_usage_flag_bit_mask::color_attachment |
        erhe::graphics::Image_usage_flag_bit_mask::sampled          |
        erhe::graphics::Image_usage_flag_bit_mask::transfer_src;
    if (use_mipmaps) {
        usage_mask |= erhe::graphics::Image_usage_flag_bit_mask::transfer_dst;
    }
    std::shared_ptr<erhe::graphics::Texture> texture = std::make_shared<erhe::graphics::Texture>(
        m_device,
        erhe::graphics::Texture_create_info{
            .device      = m_device,
            .usage_mask  = usage_mask,
            .type        = erhe::graphics::Texture_type::texture_2d,
            .pixelformat = to_dataformat(options.format),
            .use_mipmaps = use_mipmaps,
            .width       = std::max(1, width),
            .height      = std::max(1, height),
            .debug_label = erhe::utility::Debug_label{"texture graph target"}
        }
    );
    return texture;
}

auto Texture_renderer::get_sampler(const Texture_sample_binding& binding) const -> const erhe::graphics::Sampler&
{
    // The texture carries the resolved format and mip chain; the binding carries the requested filter.
    Texture_target_filter filter = binding.options.filter;
    const erhe::dataformat::Format pixelformat = binding.texture->get_pixelformat();
    for (std::size_t i = 0; i < texture_target_format_count; ++i) {
        if ((to_dataformat(static_cast<Texture_target_format>(i)) == pixelformat) && !m_format_filterable[i]) {
            filter = Texture_target_filter::nearest;
        }
    }
    const Texture_target_mipmap mipmap =
        ((binding.options.mipmap == Texture_target_mipmap::generated) && (binding.texture->get_level_count() > 1))
            ? Texture_target_mipmap::generated
            : Texture_target_mipmap::none;
    return *m_samplers[sampler_index(filter, mipmap)];
}

auto Texture_renderer::get_compiled(
    const std::string&                                fragment_body,
    const std::vector<erhe::texgen::Uniform>&         uniforms,
    const std::vector<erhe::texgen::Sampler_binding>& sampler_decls
) -> Compiled*
{
    const std::size_t hash = program_key(fragment_body, uniforms, sampler_decls);
    const auto it = m_cache.find(hash);
    if (it != m_cache.end()) {
        return &it->second;
    }

    Compiled compiled{};
    compiled.has_ubo      = !uniforms.empty();
    compiled.has_samplers = !sampler_decls.empty();

    const std::string full_fragment_source = std::string{c_fragment_varying} + fragment_body;

    // Pick / build the bind group layout. When the composition samples buffers,
    // build a dedicated layout (UBO at binding 0, if any, plus one
    // combined_image_sampler per buffer); otherwise reuse the shared UBO / empty
    // layout. The sampler declarations (layout(binding=...) uniform sampler2D
    // tex_N;) are synthesized by erhe from these bindings, so the fragment body
    // must only reference tex_N, never declare it (see composer none mode).
    if (compiled.has_samplers) {
        std::vector<erhe::graphics::Bind_group_layout_binding> bindings;
        if (compiled.has_ubo) {
            bindings.push_back(
                erhe::graphics::Bind_group_layout_binding{
                    .binding_point = 0u,
                    .type          = erhe::graphics::Binding_type::uniform_buffer,
                    .stage_flags   = erhe::graphics::Shader_stage_flags::fragment
                }
            );
        }
        for (const erhe::texgen::Sampler_binding& sampler : sampler_decls) {
            compiled.sampler_binding_points.push_back(sampler.binding);
            bindings.push_back(
                erhe::graphics::Bind_group_layout_binding{
                    .binding_point   = static_cast<uint32_t>(sampler.binding),
                    .type            = erhe::graphics::Binding_type::combined_image_sampler,
                    .sampler_aspect  = erhe::graphics::Sampler_aspect::color,
                    .name            = std::string_view{sampler.name},
                    .glsl_type       = erhe::graphics::Glsl_type::sampler_2d,
                    .is_texture_heap = false,
                    .stage_flags     = erhe::graphics::Shader_stage_flags::fragment
                }
            );
        }
        compiled.sampler_layout = std::make_unique<erhe::graphics::Bind_group_layout>(
            m_device,
            erhe::graphics::Bind_group_layout_create_info{
                .bindings          = std::move(bindings),
                .debug_label       = erhe::utility::Debug_label{"texture graph ubo+sampler layout"},
                .uses_texture_heap = false
            }
        );
    }
    const erhe::graphics::Bind_group_layout& layout =
        compiled.has_samplers ? *compiled.sampler_layout
                              : (compiled.has_ubo ? *m_ubo_layout : *m_empty_layout);

    // Build the std140 UBO block "params" from the ordered uniform list (only
    // when the composition actually has uniforms).
    std::unique_ptr<erhe::graphics::Shader_resource> ubo_block;
    std::vector<const erhe::graphics::Shader_resource*> interface_blocks;
    if (compiled.has_ubo) {
        ubo_block = std::make_unique<erhe::graphics::Shader_resource>(
            m_device,
            erhe::graphics::Shader_resource::Block_create_info{
                .name          = "params",
                .binding_point = 0,
                .type          = erhe::graphics::Shader_resource::Type::uniform_block
            }
        );
        for (const erhe::texgen::Uniform& uniform : uniforms) {
            erhe::graphics::Shader_resource* member =
                (uniform.kind == erhe::texgen::Uniform_kind::vec4_uniform)
                    ? ubo_block->add_vec4 (uniform.name)
                    : ubo_block->add_float(uniform.name);
            compiled.member_offsets.push_back(member->get_offset_in_parent());
        }
        compiled.ubo_bytes = ubo_block->get_size_bytes(erhe::graphics::Shader_resource::Layout::std140);
        interface_blocks.push_back(ubo_block.get());
    }

    erhe::graphics::Shader_stages_create_info shader_create_info{
        .name             = "texture_graph_fragment",
        .interface_blocks = interface_blocks,
        .fragment_outputs = m_fragment_outputs.get(),
        .no_vertex_input  = true,
        .shaders = {
            { erhe::graphics::Shader_type::vertex_shader,   std::string_view{m_vertex_source} },
            { erhe::graphics::Shader_type::fragment_shader, std::string_view{full_fragment_source} }
        },
        .bind_group_layout = &layout
    };
    // A composed program may fail to compile, link or create its pipeline; that is a result for the
    // caller, not a fatal shader error. Every backend creates the pipeline here, not at draw time.
    const erhe::graphics::Shader_error_capture error_capture{m_device};
    erhe::graphics::Shader_stages_prototype prototype = erhe::graphics::build_shader_stages(m_device, shader_create_info);
    if (!prototype.is_valid()) {
        compiled.error = error_capture.get_errors();
        log_graph_editor->warn("Texture graph: fragment shader failed to compile/link; keeping previous texture:\n{}", compiled.error);
        // Cache the failure (valid == false) so the same bad source is not
        // recompiled every frame until the composition text changes.
        const std::pair<std::unordered_map<std::size_t, Texture_renderer::Compiled>::iterator, bool> inserted = m_cache.emplace(hash, std::move(compiled));
        return &inserted.first->second;
    }
    compiled.shader_stages = std::make_unique<erhe::graphics::Shader_stages>(m_device, std::move(prototype));
    if (!compiled.shader_stages->is_valid()) {
        compiled.error = error_capture.get_errors();
        log_graph_editor->warn("Texture graph: shader stages are not valid; keeping previous texture:\n{}", compiled.error);
        const std::pair<std::unordered_map<std::size_t, Texture_renderer::Compiled>::iterator, bool> inserted = m_cache.emplace(hash, std::move(compiled));
        return &inserted.first->second;
    }

    compiled.layout = &layout;
    compiled.valid  = true;
    const std::pair<std::unordered_map<std::size_t, Texture_renderer::Compiled>::iterator, bool> inserted = m_cache.emplace(hash, std::move(compiled));
    return &inserted.first->second;
}

auto Texture_renderer::get_pipeline(Compiled& compiled, const Texture_target_format format) -> const erhe::graphics::Render_pipeline*
{
    std::unique_ptr<erhe::graphics::Render_pipeline>& pipeline = compiled.pipelines[format_index(format)];
    if (pipeline) {
        return pipeline.get();
    }

    // Matches the render pass of render_into(): one sampled color attachment, no depth.
    // Size is not part of the format hash, so one pipeline serves all target sizes.
    erhe::graphics::Render_pipeline_create_info pipeline_create_info;
    pipeline_create_info.base.input_assembly                    = erhe::graphics::Input_assembly_state::triangle;
    pipeline_create_info.base.rasterization                     = erhe::graphics::Rasterization_state::cull_mode_none;
    pipeline_create_info.base.depth_stencil.depth_test_enable   = false;
    pipeline_create_info.base.depth_stencil.depth_write_enable  = false;
    pipeline_create_info.base.depth_stencil.stencil_test_enable = false;
    pipeline_create_info.base.bind_group_layout                 = compiled.layout;
    pipeline_create_info.base.color_blend                       = &erhe::graphics::Color_blend_state::color_blend_disabled;
    pipeline_create_info.shader_stages                          = compiled.shader_stages.get();
    pipeline_create_info.vertex_input                           = nullptr;
    pipeline_create_info.color_attachment_count                 = 1;
    pipeline_create_info.color_attachment_formats[0]            = to_dataformat(format);
    pipeline_create_info.sample_count                           = 1;

    // Every backend creates the pipeline here, not at draw time.
    const erhe::graphics::Shader_error_capture error_capture{m_device};
    pipeline = std::make_unique<erhe::graphics::Render_pipeline>(m_device, pipeline_create_info);
    if (!pipeline->is_valid()) {
        compiled.valid = false;
        compiled.error = error_capture.get_errors();
        log_graph_editor->warn("Texture graph: render pipeline is not valid; keeping previous texture:\n{}", compiled.error);
        return nullptr;
    }
    return pipeline.get();
}

auto Texture_renderer::get_compile_error(
    const std::string&                                fragment_body,
    const std::vector<erhe::texgen::Uniform>&         uniforms,
    const std::vector<erhe::texgen::Sampler_binding>& sampler_decls
) const -> std::string
{
    const auto it = m_cache.find(program_key(fragment_body, uniforms, sampler_decls));
    if ((it == m_cache.end()) || it->second.valid) {
        return {};
    }
    return it->second.error.empty() ? std::string{"program failed to build"} : it->second.error;
}

auto Texture_renderer::render_into(
    erhe::graphics::Command_buffer&                   command_buffer,
    std::shared_ptr<erhe::graphics::Texture>&         target,
    const int                                         width,
    const int                                         height,
    const std::string&                                fragment_body,
    const std::vector<erhe::texgen::Uniform>&         uniforms,
    const std::vector<erhe::texgen::Sampler_binding>& sampler_decls,
    const std::vector<Texture_sample_binding>&        sampler_bindings,
    const Texture_target_options&                     target_options
) -> bool
{
    if (!command_buffer.is_recording()) {
        return false; // window hidden / no swapchain image this frame
    }

    Compiled* compiled = get_compiled(fragment_body, uniforms, sampler_decls);
    if ((compiled == nullptr) || !compiled->valid) {
        return false; // compile failure - keep previous texture
    }
    const Texture_target_options options = resolve_target_options(target_options);
    const erhe::graphics::Render_pipeline* pipeline = get_pipeline(*compiled, options.format);
    if (pipeline == nullptr) {
        return false;
    }

    // Resolve every declared sampler to a texture before opening the render
    // pass. A buffer that has not produced its texture yet (first frame after a
    // structural edit) makes the whole draw a no-op, keeping the previous good
    // target rather than binding an incomplete descriptor set. An image node
    // without a texture never reaches here: its output has no producer.
    if (compiled->has_samplers) {
        for (const int binding_point : compiled->sampler_binding_points) {
            bool found = false;
            for (const Texture_sample_binding& sampler_binding : sampler_bindings) {
                if ((sampler_binding.binding == binding_point) && (sampler_binding.texture != nullptr)) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                return false;
            }
        }
    }

    const int  clamped_width  = std::max(1, width);
    const int  clamped_height = std::max(1, height);
    const bool use_mipmaps    = (options.mipmap == Texture_target_mipmap::generated);
    if (
        !target ||
        (target->get_width      () != clamped_width ) ||
        (target->get_height     () != clamped_height) ||
        (target->get_pixelformat() != to_dataformat(options.format)) ||
        ((target->get_level_count() > 1) != use_mipmaps)
    ) {
        if ((options.format != target_options.format) || (options.filter != target_options.filter) || (options.mipmap != target_options.mipmap)) {
            log_graph_editor->warn(
                "Texture graph: {} is not {} on this device; the target uses {}, {} filtering{}",
                erhe::dataformat::c_str(to_dataformat(target_options.format)),
                (options.format != target_options.format) ? "renderable" : "linearly filterable",
                erhe::dataformat::c_str(to_dataformat(options.format)),
                (options.filter == Texture_target_filter::linear) ? "linear" : "nearest",
                use_mipmaps ? " and mipmaps" : ", no mipmaps"
            );
        }
        // The old target is released here; the backend frees it once the frames using it complete.
        target = make_target(clamped_width, clamped_height, options);
        // Move the fresh texture out of UNDEFINED so the render pass can declare
        // layout_before = shader_read_only_optimal uniformly.
        command_buffer.transition_texture_layout(*target, erhe::graphics::Image_layout::shader_read_only_optimal);
    }

    const erhe::graphics::Bind_group_layout& layout = *compiled->layout;

    // Upload the live uniform values into a fresh per-render UBO buffer, kept
    // alive until this frame-in-flight slot is recycled.
    std::shared_ptr<erhe::graphics::Buffer> ubo;
    if (compiled->has_ubo && (compiled->ubo_bytes > 0)) {
        ubo = std::make_shared<erhe::graphics::Buffer>(
            m_device,
            erhe::graphics::Buffer_create_info{
                .capacity_byte_count                    = compiled->ubo_bytes,
                .memory_allocation_create_flag_bit_mask = erhe::graphics::Memory_allocation_create_flag_bit_mask::mapped,
                .usage                                  = erhe::graphics::Buffer_usage::uniform,
                .required_memory_property_bit_mask      =
                    erhe::graphics::Memory_property_flag_bit_mask::host_read |
                    erhe::graphics::Memory_property_flag_bit_mask::host_write,
                .preferred_memory_property_bit_mask     =
                    erhe::graphics::Memory_property_flag_bit_mask::host_coherent |
                    erhe::graphics::Memory_property_flag_bit_mask::host_persistent,
                .debug_label = erhe::utility::Debug_label{"texture graph ubo"}
            }
        );
        const std::span<std::byte> mapped = ubo->map_bytes(0, compiled->ubo_bytes);
        std::memset(mapped.data(), 0, compiled->ubo_bytes);
        for (std::size_t i = 0, end = uniforms.size(); i < end; ++i) {
            const erhe::texgen::Uniform& uniform = uniforms[i];
            const std::size_t            offset  = compiled->member_offsets[i];
            const std::size_t            count   = (uniform.kind == erhe::texgen::Uniform_kind::vec4_uniform) ? 4u : 1u;
            std::memcpy(mapped.data() + offset, uniform.value.data(), count * sizeof(float));
        }
        ubo->unmap();
        m_ubo_ring[m_current_slot].push_back(ubo);
    }

    erhe::graphics::Render_pass_descriptor descriptor{};
    descriptor.color_attachments[0].texture       = target.get();
    descriptor.color_attachments[0].clear_value   = std::array<double, 4>{0.0, 0.0, 0.0, 1.0};
    descriptor.color_attachments[0].load_action   = erhe::graphics::Load_action::Clear;
    descriptor.color_attachments[0].store_action  = erhe::graphics::Store_action::Store;
    descriptor.color_attachments[0].usage_before  = erhe::graphics::Image_usage_flag_bit_mask::sampled;
    descriptor.color_attachments[0].layout_before = erhe::graphics::Image_layout::shader_read_only_optimal;
    descriptor.color_attachments[0].usage_after   = erhe::graphics::Image_usage_flag_bit_mask::sampled;
    descriptor.color_attachments[0].layout_after  = erhe::graphics::Image_layout::shader_read_only_optimal;
    descriptor.render_target_width  = clamped_width;
    descriptor.render_target_height = clamped_height;
    descriptor.debug_label = erhe::utility::Debug_label{"texture graph render"};

    {
        erhe::graphics::Render_pass            render_pass{m_device, descriptor};
        erhe::graphics::Render_command_encoder encoder = m_device.make_render_command_encoder(command_buffer);
        const erhe::graphics::Scoped_render_pass scoped{render_pass, command_buffer};
        encoder.set_viewport_rect(0, 0, clamped_width, clamped_height);
        encoder.set_scissor_rect (0, 0, clamped_width, clamped_height);
        encoder.set_bind_group_layout(&layout);
        encoder.set_render_pipeline(*pipeline);
        if (ubo) {
            encoder.set_buffer(erhe::graphics::Buffer_target::uniform, ubo.get(), 0, compiled->ubo_bytes, 0);
        }
        // Bind each buffer texture at the sampler binding the composition assigned
        // it. set_sampled_image's binding_point is the same user-facing index in
        // the layout, in the sampler namespace (independent of the UBO at 0). Every
        // binding is guaranteed resolvable (checked before the render pass opened).
        if (compiled->has_samplers) {
            for (const int binding_point : compiled->sampler_binding_points) {
                for (const Texture_sample_binding& sampler_binding : sampler_bindings) {
                    if (sampler_binding.binding == binding_point) {
                        encoder.set_sampled_image(static_cast<uint32_t>(binding_point), *sampler_binding.texture, get_sampler(sampler_binding));
                        break;
                    }
                }
            }
        }
        encoder.draw_primitives(erhe::graphics::Primitive_type::triangle, 0, 3);
    }
    if (use_mipmaps) {
        // Leaves every level in shader_read_only layout.
        erhe::graphics::Blit_command_encoder blit_encoder = m_device.make_blit_command_encoder(command_buffer);
        blit_encoder.generate_mipmaps(target.get());
    }
    return true;
}

auto Texture_renderer::render_and_read_rgba8(
    const int                                         width,
    const int                                         height,
    const std::string&                                fragment_body,
    const std::vector<erhe::texgen::Uniform>&         uniforms,
    std::vector<std::uint8_t>&                        out_pixels,
    const std::vector<erhe::texgen::Sampler_binding>& sampler_decls,
    const std::vector<Texture_sample_binding>&        sampler_bindings
) -> bool
{
    const int         clamped_width  = std::max(1, width);
    const int         clamped_height = std::max(1, height);
    const std::size_t bytes_per_row  = static_cast<std::size_t>(clamped_width) * 4u;
    const std::size_t byte_count     = bytes_per_row * static_cast<std::size_t>(clamped_height);

    // Host-visible readback buffer for the texture->buffer blit.
    std::shared_ptr<erhe::graphics::Buffer> readback = std::make_shared<erhe::graphics::Buffer>(
        m_device,
        erhe::graphics::Buffer_create_info{
            .capacity_byte_count                    = byte_count,
            .memory_allocation_create_flag_bit_mask = erhe::graphics::Memory_allocation_create_flag_bit_mask::mapped,
            .usage                                  = erhe::graphics::Buffer_usage::transfer_dst | erhe::graphics::Buffer_usage::storage,
            .required_memory_property_bit_mask      =
                erhe::graphics::Memory_property_flag_bit_mask::host_read |
                erhe::graphics::Memory_property_flag_bit_mask::host_write,
            .preferred_memory_property_bit_mask     =
                erhe::graphics::Memory_property_flag_bit_mask::host_coherent |
                erhe::graphics::Memory_property_flag_bit_mask::host_persistent,
            .debug_label = erhe::utility::Debug_label{"texture graph export readback"}
        }
    );

    // Recycle the UBO ring slot for this standalone "mini-frame" so render_into
    // can push its uniform buffer (kept alive until this slot is recycled again).
    begin_frame();

    // A dedicated thread slot (not the editor frame's slot 0) so this
    // self-contained submit does not disturb the frame command buffer that is
    // still open on slot 0 while the MCP dispatch runs.
    constexpr unsigned int export_thread_slot = 7;
    erhe::graphics::Command_buffer& command_buffer = m_device.get_command_buffer(export_thread_slot);
    command_buffer.begin();

    // Passing a null target makes render_into create a fresh texture (with
    // transfer_src usage) and transition it out of UNDEFINED.
    std::shared_ptr<erhe::graphics::Texture> target;
    const bool rendered = render_into(command_buffer, target, clamped_width, clamped_height, fragment_body, uniforms, sampler_decls, sampler_bindings);
    if (!rendered || !target) {
        command_buffer.end();
        return false; // compile failure - nothing rendered
    }

    // render_into leaves the target in shader_read_only_optimal; move it to
    // transfer_src_optimal for the blit readback.
    command_buffer.transition_texture_layout(*target, erhe::graphics::Image_layout::transfer_src_optimal);
    erhe::graphics::Blit_command_encoder blit = m_device.make_blit_command_encoder(command_buffer);
    blit.copy_from_texture(
        erhe::graphics::Texture_location{.texture = target.get(), .slice = 0, .level = 0, .origin = glm::ivec3{0, 0, 0}},
        glm::ivec3{clamped_width, clamped_height, 1},
        erhe::graphics::Buffer_texel_location{.buffer = readback.get(), .offset = 0, .bytes_per_row = static_cast<std::uintptr_t>(bytes_per_row), .bytes_per_image = static_cast<std::uintptr_t>(byte_count)}
    );
    command_buffer.end();

    erhe::graphics::Command_buffer* command_buffers[] = { &command_buffer };
    m_device.submit_command_buffers(std::span<erhe::graphics::Command_buffer* const>{command_buffers});
    m_device.wait_idle();

    const std::span<std::byte> mapped = readback->map_bytes(0, byte_count);
    out_pixels.resize(byte_count);
    std::memcpy(out_pixels.data(), mapped.data(), byte_count);
    readback->unmap();
    return true;
}

} // namespace editor
