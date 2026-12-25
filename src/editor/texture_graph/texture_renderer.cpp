#include "texture_graph/texture_renderer.hpp"
#include "texture_graph/bake_profile.hpp"
#include "texture_graph/texture_target_pool.hpp"
#include "assets/graph_program_item.hpp"
#include "assets/prepared_asset.hpp"
#include "editor_log.hpp"
#include "preview/preview_texture_pool.hpp"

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
#include "erhe_graphics/scoped_worker_context.hpp"
#include "erhe_graphics/shader_resource.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/texture.hpp"

#include "erhe_texgen/shader_code.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_task/task.hpp"
#include "erhe_utility/thread_roles.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <thread>
#include <functional>
#include <span>

namespace editor {

namespace {

// Self-contained submits use this thread slot, not the editor frame's slot 0,
// whose command buffer may be open while they run.
constexpr unsigned int c_standalone_thread_slot = 7;

[[nodiscard]] auto make_host_buffer(
    erhe::graphics::Device&            device,
    const std::size_t                  byte_count,
    const erhe::graphics::Buffer_usage usage,
    const char*                        label
) -> std::shared_ptr<erhe::graphics::Buffer>
{
    return std::make_shared<erhe::graphics::Buffer>(
        device,
        erhe::graphics::Buffer_create_info{
            .capacity_byte_count                    = byte_count,
            .memory_allocation_create_flag_bit_mask = erhe::graphics::Memory_allocation_create_flag_bit_mask::mapped,
            .usage                                  = usage,
            .required_memory_property_bit_mask      =
                erhe::graphics::Memory_property_flag_bit_mask::host_read |
                erhe::graphics::Memory_property_flag_bit_mask::host_write,
            .preferred_memory_property_bit_mask     =
                erhe::graphics::Memory_property_flag_bit_mask::host_coherent |
                erhe::graphics::Memory_property_flag_bit_mask::host_persistent,
            .debug_label = erhe::utility::Debug_label{label}
        }
    );
}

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
constexpr const char* c_fragment_varying =
    "layout(location = 0) in vec2 v_uv;\n";

// The composed body defines texture_graph_main(); main() calls it. An srgb8
// target stores what the composition writes: the hardware sRGB-encodes the
// fragment output, so main() decodes it first.
constexpr const char* c_fragment_main =
    "void main()\n"
    "{\n"
    "    texture_graph_main();\n"
    "}\n";
constexpr const char* c_fragment_main_srgb_target =
    "void main()\n"
    "{\n"
    "    texture_graph_main();\n"
    "    vec3 c = max(out_color.rgb, vec3(0.0));\n"
    "    out_color.rgb = mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), greaterThan(c, vec3(0.04045)));\n"
    "}\n";

// The program's UBO block and sampler layout come from the lists, so equal
// text with other lists (unreferenced uniforms in another order) is another
// program; an srgb8 target has its own main(), so it is another program too.
[[nodiscard]] auto program_key(
    const std::string&                                fragment_body,
    const std::vector<erhe::texgen::Uniform>&         uniforms,
    const std::vector<erhe::texgen::Sampler_binding>& sampler_decls,
    const Texture_target_format                       format
) -> std::size_t
{
    std::size_t hash = std::hash<std::string>{}(fragment_body);
    const auto combine = [&hash](const std::size_t value) {
        hash ^= value + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2);
    };
    combine((format == Texture_target_format::srgb8) ? 1u : 0u);
    for (const erhe::texgen::Uniform& uniform : uniforms) {
        combine(std::hash<std::string>{}(uniform.name));
        combine(static_cast<std::size_t>(uniform.kind));
        combine(uniform.array_value.size());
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
        case Texture_target_format::srgb8:   return erhe::dataformat::Format::format_8_vec4_srgb;
        case Texture_target_format::unorm8_red:  return erhe::dataformat::Format::format_8_scalar_unorm;
        case Texture_target_format::float16_red: return erhe::dataformat::Format::format_16_scalar_float;
        case Texture_target_format::float32_red: return erhe::dataformat::Format::format_32_scalar_float;
        default:                             return erhe::dataformat::Format::format_8_vec4_unorm;
    }
}

auto red_target_format(const Texture_target_format format) -> Texture_target_format
{
    switch (format) {
        case Texture_target_format::unorm8:  return Texture_target_format::unorm8_red;
        case Texture_target_format::float16: return Texture_target_format::float16_red;
        case Texture_target_format::float32: return Texture_target_format::float32_red;
        default:                             return format;
    }
}

auto is_red_target_format(const Texture_target_format format) -> bool
{
    return (format == Texture_target_format::unorm8_red) || (format == Texture_target_format::float16_red) || (format == Texture_target_format::float32_red);
}

Texture_renderer::Texture_renderer(erhe::graphics::Device& device, tf::Executor* const executor, Preview_texture_pool& preview_texture_pool)
    : m_device              {device}
    , m_preview_texture_pool{preview_texture_pool}
    , m_vertex_source       {make_vertex_source(device)}
    , m_executor            {executor}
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

Texture_renderer::~Texture_renderer() noexcept
{
    std::unique_lock<std::mutex> lock{m_job_mutex};
    // A job that has not started builds nothing; a deferred one was never spawned.
    for (const std::unique_ptr<Compile_job>& job : m_jobs) {
        if (job->state == Compile_job_state::queued) {
            job->superseded = true;
        }
    }
    m_job_done.wait(
        lock,
        [this]() -> bool {
            return std::all_of(
                m_jobs.begin(), m_jobs.end(),
                [](const std::unique_ptr<Compile_job>& job) -> bool {
                    return (job->state == Compile_job_state::done) || (job->state == Compile_job_state::deferred);
                }
            );
        }
    );
}

void Texture_renderer::Compile_job::take_inputs(Compile_job& newer)
{
    key             = newer.key;
    format          = newer.format;
    fragment_source = std::move(newer.fragment_source);
    ubo_block       = std::move(newer.ubo_block);
    prepared_asset  = std::move(newer.prepared_asset);
    stages          = std::move(newer.stages);
    installed       = newer.installed;
}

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

auto Texture_target_shape::get_byte_count() const -> std::size_t
{
    int level_count = 1;
    if (mipmap == Texture_target_mipmap::generated) {
        for (int size = std::max(width, height); size > 1; size >>= 1) {
            ++level_count;
        }
    }
    return erhe::dataformat::get_mip_chain_byte_count(
        to_dataformat(format), static_cast<std::size_t>(width), static_cast<std::size_t>(height), static_cast<std::size_t>(level_count)
    );
}

auto Texture_renderer::get_target_shape(const int width, const int height, const Texture_target_options& options) const -> Texture_target_shape
{
    const Texture_target_options resolved = resolve_target_options(options);
    return Texture_target_shape{.width = std::max(1, width), .height = std::max(1, height), .format = resolved.format, .mipmap = resolved.mipmap};
}

Texture_renderer::Scoped_target_pool::Scoped_target_pool(Texture_renderer& renderer, Texture_target_pool* const pool)
    : m_renderer{renderer}
{
    m_renderer.m_target_pool = pool;
}

Texture_renderer::Scoped_target_pool::~Scoped_target_pool() noexcept
{
    m_renderer.m_target_pool = nullptr;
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

auto combine_program_states(const Texture_program_state lhs, const Texture_program_state rhs) -> Texture_program_state
{
    if ((lhs == Texture_program_state::pending) || (rhs == Texture_program_state::pending)) {
        return Texture_program_state::pending;
    }
    if ((lhs == Texture_program_state::failed) || (rhs == Texture_program_state::failed)) {
        return Texture_program_state::failed;
    }
    return Texture_program_state::ready;
}

auto Texture_renderer::make_stages_job(
    const std::size_t                                 key,
    const Texture_target_format                       format,
    const std::string&                                fragment_body,
    const std::vector<erhe::texgen::Uniform>&         uniforms,
    const std::vector<erhe::texgen::Sampler_binding>& sampler_decls
) -> std::unique_ptr<Compile_job>
{
    std::unique_ptr<Compile_job> job = std::make_unique<Compile_job>();
    job->key             = key;
    job->format          = format;
    job->fragment_source = std::string{c_fragment_varying} + fragment_body + ((format == Texture_target_format::srgb8) ? c_fragment_main_srgb_target : c_fragment_main);
    job->stages          = std::make_unique<Compiled>();
    job->prepared_asset  = m_prepared_asset;
    Compiled& compiled = *job->stages;
    compiled.has_ubo      = !uniforms.empty();
    compiled.has_samplers = !sampler_decls.empty();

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
    compiled.layout =
        compiled.has_samplers ? compiled.sampler_layout.get()
                              : (compiled.has_ubo ? m_ubo_layout.get() : m_empty_layout.get());

    // Build the std140 UBO block "params" from the ordered uniform list (only
    // when the composition actually has uniforms).
    if (compiled.has_ubo) {
        job->ubo_block = std::make_unique<erhe::graphics::Shader_resource>(
            m_device,
            erhe::graphics::Shader_resource::Block_create_info{
                .name          = "params",
                .binding_point = 0,
                .type          = erhe::graphics::Shader_resource::Type::uniform_block
            }
        );
        for (const erhe::texgen::Uniform& uniform : uniforms) {
            erhe::graphics::Shader_resource* member = nullptr;
            switch (uniform.kind) {
                case erhe::texgen::Uniform_kind::float_uniform:      member = job->ubo_block->add_float(uniform.name); break;
                case erhe::texgen::Uniform_kind::vec4_uniform:       member = job->ubo_block->add_vec4 (uniform.name); break;
                case erhe::texgen::Uniform_kind::vec4_array_uniform: member = job->ubo_block->add_vec4 (uniform.name, uniform.array_value.size()); break;
                default: ERHE_FATAL("Texture_renderer: unsupported uniform kind");
            }
            compiled.member_offsets.push_back(member->get_offset_in_parent());
        }
        compiled.ubo_bytes = job->ubo_block->get_size_bytes(erhe::graphics::Shader_resource::Layout::std140);
    }
    return job;
}

void Texture_renderer::build(Compile_job& job) const
{
    const std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();
    if (job.stages) {
        build_stages(job);
    } else {
        build_pipeline(job, *job.installed);
    }
    const std::chrono::steady_clock::time_point end_time = std::chrono::steady_clock::now();
    const bool on_main_thread = (std::this_thread::get_id() == erhe::utility::Thread_roles::get_main_thread());
    log_graph_editor->debug(
        "Texture graph: built {} {:016x} in {} ms on {}",
        !job.stages ? "pipeline" : (job.stages->is_prepared ? "prepared program" : "program"),
        job.key,
        std::chrono::duration_cast<std::chrono::milliseconds>(end_time - start_time).count(),
        on_main_thread ? "the main thread" : "a worker thread"
    );
}

auto Texture_renderer::make_stages_create_info(const Compile_job& job) const -> erhe::graphics::Shader_stages_create_info
{
    std::vector<const erhe::graphics::Shader_resource*> interface_blocks;
    if (job.ubo_block) {
        interface_blocks.push_back(job.ubo_block.get());
    }
    return erhe::graphics::Shader_stages_create_info{
        .name             = "texture_graph_fragment",
        .interface_blocks = interface_blocks,
        .fragment_outputs = m_fragment_outputs.get(),
        .no_vertex_input  = true,
        .shaders = {
            { erhe::graphics::Shader_type::vertex_shader,   std::string_view{m_vertex_source} },
            { erhe::graphics::Shader_type::fragment_shader, std::string_view{job.fragment_source} }
        },
        .bind_group_layout = job.stages->layout
    };
}

void Texture_renderer::build_stages(Compile_job& job) const
{
    Compiled& compiled = *job.stages;
    erhe::graphics::Shader_stages_create_info shader_create_info = make_stages_create_info(job);
    if (job.prepared_asset && erhe::graphics::uses_stage_modules(m_device)) {
        shader_create_info.stage_modules = read_graph_program_item(
            job.prepared_asset->get_store(),
            erhe::graphics::make_portable_program_source(shader_create_info).get_hash()
        );
        compiled.is_prepared = !shader_create_info.stage_modules.empty();
    }
    // A composed program may fail to compile, link or create its pipeline; that is a result for the
    // caller, not a fatal shader error. Every backend creates the pipeline here, not at draw time.
    const erhe::graphics::Shader_error_capture error_capture{m_device};
    erhe::graphics::Shader_stages_prototype prototype = erhe::graphics::build_shader_stages(m_device, shader_create_info);
    if (!prototype.is_valid()) {
        // Cached as a failure (valid == false), so the same bad source is not compiled again.
        compiled.error = error_capture.get_errors();
        log_graph_editor->warn("Texture graph: fragment shader failed to compile/link; keeping previous texture:\n{}", compiled.error);
        return;
    }
    compiled.shader_stages = std::make_unique<erhe::graphics::Shader_stages>(m_device, std::move(prototype));
    if (!compiled.shader_stages->is_valid()) {
        compiled.error = error_capture.get_errors();
        log_graph_editor->warn("Texture graph: shader stages are not valid; keeping previous texture:\n{}", compiled.error);
        return;
    }
    compiled.valid = true;
    build_pipeline(job, compiled);
    if (!job.pipeline) {
        compiled.valid = false;
        compiled.error = job.pipeline_error;
    }
}

void Texture_renderer::build_pipeline(Compile_job& job, const Compiled& compiled) const
{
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
    pipeline_create_info.color_attachment_formats[0]            = to_dataformat(job.format);
    pipeline_create_info.sample_count                           = 1;

    // Every backend creates the pipeline here, not at draw time.
    const erhe::graphics::Shader_error_capture error_capture{m_device};
    std::unique_ptr<erhe::graphics::Render_pipeline> pipeline = std::make_unique<erhe::graphics::Render_pipeline>(m_device, pipeline_create_info);
    if (!pipeline->is_valid()) {
        job.pipeline_error = error_capture.get_errors();
        log_graph_editor->warn("Texture graph: render pipeline is not valid; keeping previous texture:\n{}", job.pipeline_error);
        return;
    }
    job.pipeline = std::move(pipeline);
}

void Texture_renderer::submit(std::unique_ptr<Compile_job>&& job)
{
    Compile_job* to_spawn = nullptr;
    {
        const std::lock_guard<std::mutex> lock{m_job_mutex};
        bool requester_runs = false;
        if (job->requester != nullptr) {
            for (const std::unique_ptr<Compile_job>& existing : m_jobs) {
                if ((existing->requester != job->requester) || existing->superseded) {
                    continue;
                }
                if ((existing->state == Compile_job_state::deferred) || (existing->state == Compile_job_state::queued)) {
                    existing->take_inputs(*job);
                    return;
                }
                if (existing->state == Compile_job_state::running) {
                    requester_runs = true;
                }
            }
        }
        // At most one job of a requester is spawned at a time; take_finished_programs() spawns the next.
        job->state = requester_runs ? Compile_job_state::deferred : Compile_job_state::queued;
        if (!requester_runs) {
            to_spawn = job.get();
        }
        m_jobs.push_back(std::move(job));
    }
    if (to_spawn != nullptr) {
        spawn(*to_spawn);
    }
}

void Texture_renderer::spawn(Compile_job& job)
{
    Compile_job* const job_pointer = &job;
    // The destructor waits for every spawned job, so the task's this and job outlive it.
    erhe::task::spawn(
        *m_executor,
        [this, job_pointer]() {
            {
                const std::lock_guard<std::mutex> lock{m_job_mutex};
                if (job_pointer->superseded) {
                    job_pointer->state = Compile_job_state::done;
                    m_job_done.notify_all();
                    return;
                }
                job_pointer->state = Compile_job_state::running; // from here on its inputs are the task's
            }
            const std::optional<std::string> exception = erhe::task::run_caught([this, job_pointer]() {
                const erhe::graphics::Scoped_worker_context worker_context{m_device};
                build(*job_pointer);
            });
            if (exception.has_value()) {
                // As a program that does not compile: the requester keeps its previous texture.
                job_pointer->pipeline.reset();
                job_pointer->pipeline_error = exception.value();
                if (job_pointer->stages) {
                    job_pointer->stages->valid = false;
                    job_pointer->stages->error = exception.value();
                }
            }
            const std::lock_guard<std::mutex> lock{m_job_mutex};
            job_pointer->state = Compile_job_state::done;
            m_job_done.notify_all();
        }
    );
}

void Texture_renderer::drop_stale_jobs(const void* const requester, const std::size_t key, const Texture_target_format format)
{
    // m_jobs changes on the main thread only, so this read needs no lock.
    if ((requester == nullptr) || m_jobs.empty()) {
        return;
    }
    const std::lock_guard<std::mutex> lock{m_job_mutex};
    bool erased = false;
    for (std::unique_ptr<Compile_job>& job : m_jobs) {
        if ((job->requester != requester) || job->superseded || ((job->key == key) && (job->format == format))) {
            continue;
        }
        if (job->state == Compile_job_state::queued) {
            job->superseded = true; // its task finishes it without a build
        } else if (job->state == Compile_job_state::deferred) {
            job.reset();
            erased = true;
        }
    }
    if (erased) {
        std::erase_if(m_jobs, [](const std::unique_ptr<Compile_job>& job) -> bool { return !job; });
        ++m_program_generation; // wakes a node that waited for the dropped program
    }
}

void Texture_renderer::install(Compile_job& job)
{
    if (job.superseded) {
        return;
    }
    if (job.stages) {
        Compiled& compiled = *job.stages;
        if (job.pipeline) {
            compiled.pipelines[format_index(job.format)] = std::move(job.pipeline);
        }
        if (m_cache.try_emplace(job.key, std::move(compiled)).first->second.is_prepared) {
            ++m_prepared_program_count;
        }
        return;
    }
    const std::unordered_map<std::size_t, Compiled>::iterator it = m_cache.find(job.key);
    ERHE_VERIFY(it != m_cache.end());
    if (job.pipeline) {
        it->second.pipelines[format_index(job.format)] = std::move(job.pipeline);
    } else {
        it->second.valid = false;
        it->second.error = job.pipeline_error;
    }
}

auto Texture_renderer::take_finished_programs() -> std::uint64_t
{
    // m_jobs changes on the main thread only, so this read needs no lock.
    if (m_jobs.empty()) {
        return m_program_generation;
    }
    m_finished_scratch.clear();
    m_spawn_scratch.clear();
    {
        const std::lock_guard<std::mutex> lock{m_job_mutex};
        for (std::unique_ptr<Compile_job>& job : m_jobs) {
            if (job->state == Compile_job_state::done) {
                m_finished_scratch.push_back(std::move(job));
            }
        }
        std::erase_if(m_jobs, [](const std::unique_ptr<Compile_job>& job) -> bool { return !job; });
        // A deferred job starts once its requester has no job running.
        for (const std::unique_ptr<Compile_job>& finished : m_finished_scratch) {
            for (const std::unique_ptr<Compile_job>& job : m_jobs) {
                if ((job->state == Compile_job_state::deferred) && (job->requester == finished->requester)) {
                    job->state = Compile_job_state::queued;
                    m_spawn_scratch.push_back(job.get());
                }
            }
        }
    }
    for (Compile_job* job : m_spawn_scratch) {
        spawn(*job);
    }
    m_spawn_scratch.clear();
    if (m_finished_scratch.empty()) {
        return m_program_generation;
    }
    for (std::unique_ptr<Compile_job>& job : m_finished_scratch) {
        install(*job);
    }
    m_finished_scratch.clear();
    ++m_program_generation;
    return m_program_generation;
}

auto Texture_renderer::get_pending_program_count() const -> std::size_t
{
    const std::lock_guard<std::mutex> lock{m_job_mutex};
    return m_jobs.size();
}

auto Texture_renderer::get_program_count() const -> std::size_t
{
    return m_cache.size();
}

auto Texture_renderer::get_prepared_program_count() const -> std::size_t
{
    return m_prepared_program_count;
}

void Texture_renderer::set_prepared_asset(const std::shared_ptr<const Prepared_asset>& prepared_asset)
{
    m_prepared_asset = prepared_asset;
}

Texture_renderer::Scoped_program_collection::Scoped_program_collection(
    Texture_renderer&                                     renderer,
    std::vector<erhe::graphics::Portable_program_source>& sources
)
    : m_renderer{renderer}
{
    ERHE_VERIFY(m_renderer.m_collected_programs == nullptr);
    m_renderer.m_collected_programs = &sources;
}

Texture_renderer::Scoped_program_collection::~Scoped_program_collection() noexcept
{
    m_renderer.m_collected_programs = nullptr;
    m_renderer.m_collected_program_keys.clear();
}

auto Texture_renderer::get_deferred_render_count() const -> std::uint64_t
{
    return m_deferred_render_count;
}

void Texture_renderer::note_deferred_render()
{
    ++m_deferred_render_count;
}

void Texture_renderer::note_continuing_iteration_run()
{
    ++m_continuing_iteration_runs;
}

auto Texture_renderer::take_continuing_iteration_runs() -> std::size_t
{
    const std::size_t count = m_continuing_iteration_runs;
    m_continuing_iteration_runs = 0;
    return count;
}

auto Texture_renderer::has_job(const std::size_t key) const -> bool
{
    for (const std::unique_ptr<Compile_job>& job : m_jobs) {
        if ((job->key == key) && !job->superseded) {
            return true;
        }
    }
    return false;
}

auto Texture_renderer::has_pipeline_job(const std::size_t key, const Texture_target_format format) const -> bool
{
    for (const std::unique_ptr<Compile_job>& job : m_jobs) {
        if ((job->key == key) && (job->format == format) && !job->superseded) {
            return true;
        }
    }
    return false;
}

void Texture_renderer::wait_for_jobs(const std::size_t key)
{
    {
        std::unique_lock<std::mutex> lock{m_job_mutex};
        for (const std::unique_ptr<Compile_job>& job : m_jobs) {
            if ((job->key == key) && (job->state == Compile_job_state::deferred)) {
                job->state = Compile_job_state::queued;
                spawn(*job);
            }
        }
        m_job_done.wait(
            lock,
            [this, key]() -> bool {
                for (const std::unique_ptr<Compile_job>& job : m_jobs) {
                    if ((job->key == key) && (job->state != Compile_job_state::done)) {
                        return false;
                    }
                }
                return true;
            }
        );
    }
    static_cast<void>(take_finished_programs());
}

auto Texture_renderer::request_compiled(
    const std::string&                                fragment_body,
    const std::vector<erhe::texgen::Uniform>&         uniforms,
    const std::vector<erhe::texgen::Sampler_binding>& sampler_decls,
    const Texture_target_format                       format,
    const Compile_site                                site,
    const void* const                                 requester,
    Compiled*&                                        out_compiled
) -> Texture_program_state
{
    out_compiled = nullptr;
    const std::size_t key = program_key(fragment_body, uniforms, sampler_decls, format);
    const bool use_task = (site == Compile_site::task) && (m_executor != nullptr) && m_device.supports_worker_contexts();
    std::unique_ptr<Compile_job> job;
    const std::unordered_map<std::size_t, Compiled>::iterator it = m_cache.find(key);
    if (it != m_cache.end()) {
        Compiled& compiled = it->second;
        if (!compiled.valid) {
            drop_stale_jobs(requester, key, format);
            return Texture_program_state::failed;
        }
        out_compiled = &compiled;
        if (compiled.pipelines[format_index(format)]) {
            drop_stale_jobs(requester, key, format);
            return Texture_program_state::ready;
        }
        if (has_pipeline_job(key, format)) {
            drop_stale_jobs(requester, key, format);
            ++m_deferred_render_count;
            return Texture_program_state::pending;
        }
        job = std::make_unique<Compile_job>();
        job->key       = key;
        job->format    = format;
        job->installed = &compiled;
    } else {
        if (has_job(key)) {
            // A stages job of another format is still running; this format's pipeline follows it.
            drop_stale_jobs(requester, key, format);
            ++m_deferred_render_count;
            return Texture_program_state::pending;
        }
        job = make_stages_job(key, format, fragment_body, uniforms, sampler_decls);
    }
    if (use_task) {
        // submit() hands the job to the requester's job that has not started, if there is one.
        job->requester = requester;
        submit(std::move(job));
        ++m_deferred_render_count;
        return Texture_program_state::pending;
    }
    drop_stale_jobs(requester, key, format);
    build(*job);
    install(*job);
    Compiled& compiled = m_cache.at(key);
    if (!compiled.valid) {
        out_compiled = nullptr;
        return Texture_program_state::failed;
    }
    out_compiled = &compiled;
    return Texture_program_state::ready;
}

auto Texture_renderer::request_program(
    const std::string&                                fragment_body,
    const std::vector<erhe::texgen::Uniform>&         uniforms,
    const std::vector<erhe::texgen::Sampler_binding>& sampler_decls,
    const Texture_target_options&                     target_options,
    const std::shared_ptr<erhe::graphics::Texture>&   requester
) -> Texture_program_state
{
    const Texture_target_format format = resolve_target_options(target_options).format;
    if (m_collected_programs != nullptr) {
        const std::size_t key = program_key(fragment_body, uniforms, sampler_decls, format);
        if (m_collected_program_keys.insert(key).second) {
            const std::unique_ptr<Compile_job> job = make_stages_job(key, format, fragment_body, uniforms, sampler_decls);
            m_collected_programs->push_back(erhe::graphics::make_portable_program_source(make_stages_create_info(*job)));
        }
        return Texture_program_state::ready;
    }
    Compiled* compiled = nullptr;
    return request_compiled(fragment_body, uniforms, sampler_decls, format, Compile_site::task, &requester, compiled);
}

auto Texture_renderer::get_compile_error(
    const std::string&                                fragment_body,
    const std::vector<erhe::texgen::Uniform>&         uniforms,
    const std::vector<erhe::texgen::Sampler_binding>& sampler_decls,
    const Texture_target_format                       format
) const -> std::string
{
    const auto it = m_cache.find(program_key(fragment_body, uniforms, sampler_decls, format));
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
    const Texture_target_options&                     target_options,
    const Texture_target_owner                        target_owner
) -> bool
{
    if (!command_buffer.is_recording()) {
        return false; // window hidden / no swapchain image this frame
    }

    const Texture_target_options options = resolve_target_options(target_options);
    Compiled* compiled = nullptr;
    const Texture_program_state state = request_compiled(fragment_body, uniforms, sampler_decls, options.format, Compile_site::task, &target, compiled);
    if (state != Texture_program_state::ready) {
        return false; // compile failure or pending - keep previous texture
    }
    const erhe::graphics::Render_pipeline* pipeline = compiled->pipelines[format_index(options.format)].get();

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
    const bool is_preview     = (target_owner == Texture_target_owner::preview_pool);
    std::shared_ptr<erhe::graphics::Texture> next_preview; // target keeps the old picture until this one is recorded
    if (
        !target ||
        (Preview_texture_pool::is_pool_texture(target) != is_preview) ||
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
        if (is_preview) {
            ERHE_VERIFY(use_mipmaps && (clamped_width == clamped_height)); // the shape of the pool's textures
            next_preview = m_preview_texture_pool.acquire(Preview_texture_key{.size = clamped_width, .pixelformat = to_dataformat(options.format)});
            command_buffer.transition_texture_layout(*next_preview, erhe::graphics::Image_layout::shader_read_only_optimal);
        } else {
            // The old target is released here; the backend frees it once the frames using it complete.
            const Texture_target_shape shape = get_target_shape(clamped_width, clamped_height, options);
            if (m_target_pool != nullptr) {
                m_target_pool->recycle(std::move(target));
                target = m_target_pool->take(shape);
            }
            if ((m_target_pool == nullptr) || !target) {
                target = make_target(clamped_width, clamped_height, options);
                // Move the fresh texture out of UNDEFINED so the render pass can declare
                // layout_before = shader_read_only_optimal uniformly.
                command_buffer.transition_texture_layout(*target, erhe::graphics::Image_layout::shader_read_only_optimal);
                if (m_target_pool != nullptr) {
                    m_target_pool->note_lent(*target, shape);
                }
            }
        }
    }
    erhe::graphics::Texture* const color_texture = next_preview ? next_preview.get() : target.get();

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
            if (uniform.kind == erhe::texgen::Uniform_kind::vec4_array_uniform) {
                // std140 vec4 array: 16-byte stride, the same as the packed elements
                std::memcpy(mapped.data() + offset, uniform.array_value.data(), uniform.array_value.size() * sizeof(std::array<float, 4>));
                continue;
            }
            const std::size_t count = (uniform.kind == erhe::texgen::Uniform_kind::vec4_uniform) ? 4u : 1u;
            std::memcpy(mapped.data() + offset, uniform.value.data(), count * sizeof(float));
        }
        ubo->unmap();
        m_ubo_ring[m_current_slot].push_back(ubo);
    }

    erhe::graphics::Render_pass_descriptor descriptor{};
    descriptor.color_attachments[0].texture       = color_texture;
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
        blit_encoder.generate_mipmaps(color_texture);
    }
    if (next_preview) {
        target = std::move(next_preview);
    }
    ++m_render_count;
    return true;
}

auto Texture_renderer::get_render_count() const -> std::uint64_t
{
    return m_render_count;
}

auto Texture_renderer::render_and_read(
    const int                                         width,
    const int                                         height,
    const std::string&                                fragment_body,
    const std::vector<erhe::texgen::Uniform>&         uniforms,
    std::vector<std::uint8_t>&                        out_pixels,
    const std::vector<erhe::texgen::Sampler_binding>& sampler_decls,
    const std::vector<Texture_sample_binding>&        sampler_bindings,
    const Texture_target_format                       format
) -> bool
{
    const Texture_target_options target_options = resolve_target_options(Texture_target_options{.format = format});
    if (target_options.format != format) {
        return false; // not renderable on this device; the caller reads texels of format
    }

    // Never an image of another program: wait for a pending one, compile an absent one in place.
    {
        const std::size_t key = program_key(fragment_body, uniforms, sampler_decls, format);
        if (has_job(key)) {
            wait_for_jobs(key);
        }
        Compiled* compiled = nullptr;
        const Texture_program_state state = request_compiled(
            fragment_body, uniforms, sampler_decls, format, Compile_site::in_place, nullptr, compiled
        );
        if (state != Texture_program_state::ready) {
            return false;
        }
    }

    const int         clamped_width  = std::max(1, width);
    const int         clamped_height = std::max(1, height);
    const std::size_t bytes_per_row  = static_cast<std::size_t>(clamped_width) * erhe::dataformat::get_format_size_bytes(to_dataformat(format));
    const std::size_t byte_count     = bytes_per_row * static_cast<std::size_t>(clamped_height);

    // Host-visible readback buffer for the texture->buffer blit.
    std::shared_ptr<erhe::graphics::Buffer> readback = make_host_buffer(
        m_device, byte_count, erhe::graphics::Buffer_usage::transfer_dst | erhe::graphics::Buffer_usage::storage, "texture graph export readback"
    );

    // Recycle the UBO ring slot for this standalone "mini-frame" so render_into
    // can push its uniform buffer (kept alive until this slot is recycled again).
    begin_frame();

    erhe::graphics::Command_buffer& command_buffer = m_device.get_command_buffer(c_standalone_thread_slot);
    command_buffer.begin();

    // Passing a null target makes render_into create a fresh texture (with
    // transfer_src usage) and transition it out of UNDEFINED.
    std::shared_ptr<erhe::graphics::Texture> target;
    const bool rendered = render_into(
        command_buffer, target, clamped_width, clamped_height, fragment_body, uniforms, sampler_decls, sampler_bindings,
        target_options
    );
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

    if (m_device.submit_command_buffer_and_wait(command_buffer) != erhe::graphics::Submit_status::completed) { // mid-frame safe, unlike wait_idle()
        return false;
    }

    const std::span<std::byte> mapped = readback->map_bytes(0, byte_count);
    out_pixels.resize(byte_count);
    std::memcpy(out_pixels.data(), mapped.data(), byte_count);
    readback->unmap();
    return true;
}

auto Texture_renderer::read_level_0(const erhe::graphics::Texture& texture, std::vector<std::uint8_t>& out_pixels) -> bool
{
    const erhe::dataformat::Format format = texture.get_pixelformat();
    if (erhe::dataformat::is_block_compressed(format)) {
        return false;
    }
    const int         width         = texture.get_width();
    const int         height        = texture.get_height();
    const std::size_t bytes_per_row = static_cast<std::size_t>(width) * erhe::dataformat::get_format_size_bytes(format);
    const std::size_t byte_count    = bytes_per_row * static_cast<std::size_t>(height);
    if (byte_count == 0) {
        return false;
    }
    const Scoped_bake_span span{"readback", texture.get_name()};

    std::shared_ptr<erhe::graphics::Buffer> readback = make_host_buffer(
        m_device, byte_count, erhe::graphics::Buffer_usage::transfer_dst, "texture graph bake readback"
    );
    erhe::graphics::Command_buffer& command_buffer = m_device.get_command_buffer(c_standalone_thread_slot);
    command_buffer.begin();
    {
        erhe::graphics::Blit_command_encoder blit = m_device.make_blit_command_encoder(command_buffer);
        blit.copy_from_texture(
            erhe::graphics::Texture_location{.texture = &texture, .slice = 0, .level = 0, .origin = glm::ivec3{0, 0, 0}},
            glm::ivec3{width, height, 1},
            erhe::graphics::Buffer_texel_location{.buffer = readback.get(), .offset = 0, .bytes_per_row = static_cast<std::uintptr_t>(bytes_per_row), .bytes_per_image = static_cast<std::uintptr_t>(byte_count)}
        );
    }
    command_buffer.end();
    if (m_device.submit_command_buffer_and_wait(command_buffer) != erhe::graphics::Submit_status::completed) { // mid-frame safe, unlike wait_idle()
        return false;
    }

    const std::span<std::byte> mapped = readback->map_bytes(0, byte_count);
    out_pixels.resize(byte_count);
    std::memcpy(out_pixels.data(), mapped.data(), byte_count);
    readback->unmap();
    return true;
}

auto Texture_renderer::make_texture(
    const erhe::dataformat::Format      format,
    const int                           width,
    const int                           height,
    const int                           level_count,
    const std::span<const std::uint8_t> data,
    const std::string&                  name
) -> std::shared_ptr<erhe::graphics::Texture>
{
    const std::size_t byte_count = erhe::dataformat::get_mip_chain_byte_count(
        format, static_cast<std::size_t>(width), static_cast<std::size_t>(height), static_cast<std::size_t>(level_count)
    );
    if ((level_count < 1) || (byte_count == 0) || (data.size() < byte_count)) {
        log_textures->warn("Texture graph: '{}' has {} bytes, {} levels of {} need {}", name, data.size(), level_count, erhe::dataformat::c_str(format), byte_count);
        return {};
    }
    std::shared_ptr<erhe::graphics::Texture> texture = std::make_shared<erhe::graphics::Texture>(
        m_device,
        erhe::graphics::Texture_create_info{
            .device      = m_device,
            .usage_mask  =
                erhe::graphics::Image_usage_flag_bit_mask::sampled |
                erhe::graphics::Image_usage_flag_bit_mask::transfer_dst,
            .type        = erhe::graphics::Texture_type::texture_2d,
            .pixelformat = format,
            .use_mipmaps = (level_count > 1),
            .width       = width,
            .height      = height,
            .level_count = level_count,
            .debug_label = erhe::utility::Debug_label{name}
        }
    );
    texture->set_name(name);

    std::shared_ptr<erhe::graphics::Buffer> staging = make_host_buffer(
        m_device, byte_count, erhe::graphics::Buffer_usage::transfer_src, "texture graph compressed bake staging"
    );
    const std::span<std::byte> mapped = staging->map_bytes(0, byte_count);
    std::memcpy(mapped.data(), data.data(), byte_count);
    staging->flush_and_unmap_bytes(byte_count);

    const bool is_compressed = erhe::dataformat::is_block_compressed(format);
    erhe::graphics::Command_buffer& command_buffer = m_device.get_command_buffer(c_standalone_thread_slot);
    command_buffer.begin();
    {
        // Leaves the levels in shader read layout.
        erhe::graphics::Blit_command_encoder blit = m_device.make_blit_command_encoder(command_buffer);
        std::size_t offset = 0;
        for (int level = 0; level < level_count; ++level) {
            const int         level_width      = std::max(1, width  >> level);
            const int         level_height     = std::max(1, height >> level);
            const std::size_t level_byte_count = erhe::dataformat::get_image_level_size_bytes(format, static_cast<std::size_t>(level_width), static_cast<std::size_t>(level_height));
            const std::size_t bytes_per_row    = is_compressed ? 0 : (static_cast<std::size_t>(level_width) * erhe::dataformat::get_format_size_bytes(format));
            blit.copy_from_buffer(
                erhe::graphics::Buffer_texel_location{.buffer = staging.get(), .offset = static_cast<std::uintptr_t>(offset), .bytes_per_row = static_cast<std::uintptr_t>(bytes_per_row), .bytes_per_image = static_cast<std::uintptr_t>(level_byte_count)},
                glm::ivec3{level_width, level_height, 1},
                erhe::graphics::Texture_location{.texture = texture.get(), .slice = 0, .level = static_cast<std::uintptr_t>(level), .origin = glm::ivec3{0, 0, 0}}
            );
            offset += level_byte_count;
        }
    }
    command_buffer.end();
    if (m_device.submit_command_buffer_and_wait(command_buffer) != erhe::graphics::Submit_status::completed) { // mid-frame safe, unlike wait_idle()
        return {};
    }
    return texture;
}

auto Texture_renderer::make_bake_target(
    const int                           width,
    const int                           height,
    const Texture_target_options&       target_options,
    const std::span<const std::uint8_t> level_0
) -> std::shared_ptr<erhe::graphics::Texture>
{
    const Texture_target_options options       = resolve_target_options(target_options);
    const std::size_t            bytes_per_row = static_cast<std::size_t>(width) * 4u;
    const std::size_t            byte_count    = bytes_per_row * static_cast<std::size_t>(height);
    const bool is_rgba8 = (options.format == Texture_target_format::unorm8) || (options.format == Texture_target_format::srgb8);
    if (!is_rgba8 || (options.format != target_options.format) || (options.mipmap != Texture_target_mipmap::generated) || (byte_count == 0) || (level_0.size() != byte_count)) {
        return {}; // the device bakes into another target
    }
    std::shared_ptr<erhe::graphics::Texture> target  = make_target(width, height, options);
    std::shared_ptr<erhe::graphics::Buffer>  staging = make_host_buffer(
        m_device, byte_count, erhe::graphics::Buffer_usage::transfer_src, "texture graph stored bake staging"
    );
    const std::span<std::byte> mapped = staging->map_bytes(0, byte_count);
    std::memcpy(mapped.data(), level_0.data(), byte_count);
    staging->flush_and_unmap_bytes(byte_count);

    erhe::graphics::Command_buffer& command_buffer = m_device.get_command_buffer(c_standalone_thread_slot);
    command_buffer.begin();
    command_buffer.transition_texture_layout(*target, erhe::graphics::Image_layout::shader_read_only_optimal);
    {
        erhe::graphics::Blit_command_encoder blit = m_device.make_blit_command_encoder(command_buffer);
        blit.copy_from_buffer(
            erhe::graphics::Buffer_texel_location{.buffer = staging.get(), .offset = 0, .bytes_per_row = static_cast<std::uintptr_t>(bytes_per_row), .bytes_per_image = static_cast<std::uintptr_t>(byte_count)},
            glm::ivec3{width, height, 1},
            erhe::graphics::Texture_location{.texture = target.get(), .slice = 0, .level = 0, .origin = glm::ivec3{0, 0, 0}}
        );
        blit.generate_mipmaps(target.get());
    }
    command_buffer.end();
    if (m_device.submit_command_buffer_and_wait(command_buffer) != erhe::graphics::Submit_status::completed) { // mid-frame safe, unlike wait_idle()
        return {};
    }
    return target;
}

} // namespace editor
