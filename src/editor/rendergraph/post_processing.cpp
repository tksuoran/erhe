#include "rendergraph/post_processing.hpp"

#include "app_context.hpp"
#include "erhe_file/program_directories.hpp"
#include "erhe_graphics/shader_monitor.hpp"
#include "editor_log.hpp"

#include "erhe_rendergraph/rendergraph.hpp"
#include "erhe_graphics/buffer.hpp"
#include "erhe_graphics/gpu_timer.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/ring_buffer.hpp"
#include "erhe_graphics/scoped_debug_group.hpp"
#include "erhe_graphics/scoped_gpu_zone.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/span.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_graphics/texture_heap.hpp"
#include "erhe_hash/hash.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_task/parallel_batch.hpp"
#include "erhe_utility/align.hpp"
#include "erhe_utility/thread_roles.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>

namespace editor {

Post_processing::Offsets::Offsets(erhe::graphics::Shader_resource& block)
    : input_texture        {block.add_uvec2("input_texture"        )->get_offset_in_parent()}
    , downsample_texture   {block.add_uvec2("downsample_texture"   )->get_offset_in_parent()}
    , upsample_texture     {block.add_uvec2("upsample_texture"     )->get_offset_in_parent()}
    , texel_scale          {block.add_vec2 ("texel_scale"          )->get_offset_in_parent()}
    , source_lod           {block.add_float("source_lod"           )->get_offset_in_parent()}
    , level_count          {block.add_float("level_count"          )->get_offset_in_parent()}
    , upsample_radius      {block.add_float("upsample_radius"      )->get_offset_in_parent()}
    , mix_weight           {block.add_float("mix_weight"           )->get_offset_in_parent()}
    , tonemap_luminance_max{block.add_float("tonemap_luminance_max")->get_offset_in_parent()}
    , tonemap_alpha        {block.add_float("tonemap_alpha"        )->get_offset_in_parent()}
    , output_peak          {block.add_float("output_peak"          )->get_offset_in_parent()}
    , padding0             {block.add_float("padding0"             )->get_offset_in_parent()}
{
}

Post_processing_node_texture_reference::Post_processing_node_texture_reference(
    const std::shared_ptr<Post_processing_node>& node,
    const Post_processing_texture_role           role,
    const size_t                                 level
)
    : m_node {node}
    , m_role {role}
    , m_level{level}
{
};

Post_processing_node_texture_reference::~Post_processing_node_texture_reference() noexcept = default;

auto Post_processing_node_texture_reference::get_referenced_texture() const -> const erhe::graphics::Texture*
{
    const std::shared_ptr<Post_processing_node> node = m_node.lock();
    if (!node) {
        return nullptr;
    }
    erhe::utility::Thread_roles::assert_render_thread();
    switch (m_role) {
        case Post_processing_texture_role::input: {
            return node->get_consumer_input_texture(erhe::rendergraph::Rendergraph_node_key::viewport_texture).get();
        }
        case Post_processing_texture_role::downsample: {
            return (m_level < node->downsample_textures.size())
                ? node->downsample_textures.at(m_level).get()
                : nullptr;
        }
        case Post_processing_texture_role::upsample: {
            return (m_level < node->upsample_textures.size())
                ? node->upsample_textures.at(m_level).get()
                : nullptr;
        }
    }
    return nullptr;
}

// http://cdn2.gran-turismo.com/data/www/pdi_publications/PracticalHDRandWCGinGTS.pdf
// https://www.elopezr.com/temporal-aa-and-the-quest-for-the-holy-trail/
Post_processing_node::Post_processing_node(
    erhe::graphics::Device&         graphics_device,
    erhe::rendergraph::Rendergraph& rendergraph,
    Post_processing&                post_processing,
    const Post_processing_output    output,
    erhe::utility::Debug_label      debug_label
)
    : erhe::rendergraph::Rendergraph_node{rendergraph, debug_label}
    , m_graphics_device{graphics_device}
    , m_post_processing{post_processing}
    , m_output         {output}
{
    m_frame_parameters.resize(graphics_device.get_number_of_frames_in_flight());
    m_frame_output_peak.resize(graphics_device.get_number_of_frames_in_flight());
    register_input ("texture", erhe::rendergraph::Rendergraph_node_key::viewport_texture);
    register_output("texture", erhe::rendergraph::Rendergraph_node_key::viewport_texture);
}

void compute_post_processing_weights(const Post_processing_parameters& parameters, const std::size_t level_count, std::vector<float>& out)
{
    out.resize(level_count);
    if (level_count < 2) {
        if (level_count == 1) {
            out[0] = parameters.weight_c0;
        }
        return;
    }
    const float c0 = parameters.weight_c0;
    const float c1 = parameters.weight_c1;
    const float c2 = parameters.weight_c2;
    const float c3 = parameters.weight_c3;
    out[0] = c0;
    out[1] = c0;
    float max_value = 0.0f;
    for (std::size_t i = 2; i < level_count; ++i) {
        const float l = static_cast<float>(1 + level_count - i);
        const float w = c3 * std::pow(l, c2);
        out[i] = 1.0f - w;
        max_value = std::max(max_value, out[i]);
    }
    const float margin = max_value - 1.0f;
    for (std::size_t i = 2; i < level_count; ++i) {
        out[i] = out[i] - margin - c1;
    }
}

void Post_processing_node::prepare_rendergraph_node(const uint64_t frame_index)
{
    // A plain copy of the live parameters (the window's sliders are their
    // change sites); the weights vector keeps its capacity.
    m_frame_parameters.prepare(frame_index) = parameters;
    m_frame_output_peak.prepare(frame_index) = (m_output == Post_processing_output::window)
        ? m_post_processing.get_window_output_peak(m_graphics_device.get_surface_output_transfer())
        : 1.0f;
}

void Post_processing_node::set_output(const Post_processing_output output)
{
    m_output = output;
}

auto Post_processing_node::get_render_output_peak() const -> float
{
    erhe::utility::Thread_roles::assert_frame_phase(erhe::utility::Frame_phase::r_render);
    return m_frame_output_peak.get(m_graphics_device.get_frame_index());
}

auto Post_processing_node::get_render_parameters() const -> const Post_processing_parameters&
{
    erhe::utility::Thread_roles::assert_frame_phase(erhe::utility::Frame_phase::r_render);
    return m_frame_parameters.get(m_graphics_device.get_frame_index());
}

Post_processing_node::~Post_processing_node() noexcept
{
}

auto Post_processing_node::is_sized_for_input() const -> bool
{
    const std::shared_ptr<erhe::graphics::Texture>& input_texture = get_consumer_input_texture(erhe::rendergraph::Rendergraph_node_key::viewport_texture);
    if (!input_texture) {
        return false;
    }
    return
        (level0_width  == input_texture->get_width ()) &&
        (level0_height == input_texture->get_height()) &&
        (level0_width > 0) && (level0_height > 0);
}

auto Post_processing_node::update_size() -> bool
{
    erhe::utility::Thread_roles::assert_render_thread();
    erhe::utility::Thread_roles::assert_frame_phase(erhe::utility::Frame_phase::r_render);

    // Input determines the size of intermediate nodes and size of the input node for the post processing render graph node.
    // Input should be multisample resolved.

    const std::shared_ptr<erhe::graphics::Texture>& input_texture = get_consumer_input_texture(erhe::rendergraph::Rendergraph_node_key::viewport_texture);
    if (!input_texture) {
        return false; // not yet connected
    }
    const int width  = input_texture->get_width();
    const int height = input_texture->get_height();
    if ((level0_width == width) && (level0_height == height)) {
        return (width > 0) && (height > 0);
    }

    // Defer destruction of old resources until after Rendergraph::execute()
    // completes (this is the render phase, the only phase that reads the
    // pyramid). ImGui hosts executing in this frame may already have
    // resolved these textures via Texture_reference::get_referenced_texture().
    class Old_resources
    {
    public:
        // Destruction order is reverse of declaration. GPU timers are
        // declared LAST so they destruct FIRST -- each timer is registered
        // with its render pass and must die before the pass it points at.
        // (Render_pass::~Render_pass would otherwise null out the timer's
        // back-pointer, which works but is not the intended ownership.)
        std::vector<std::shared_ptr<erhe::graphics::Texture>>     downsample_textures;
        std::vector<std::shared_ptr<erhe::graphics::Texture>>     upsample_textures;
        std::vector<std::unique_ptr<erhe::graphics::Render_pass>> downsample_render_passes;
        std::vector<std::unique_ptr<erhe::graphics::Render_pass>> upsample_render_passes;
        std::vector<std::string>                                  downsample_gpu_timer_labels;
        std::vector<std::string>                                  upsample_gpu_timer_labels;
        std::vector<std::unique_ptr<erhe::graphics::Gpu_timer>>   downsample_gpu_timers;
        std::vector<std::unique_ptr<erhe::graphics::Gpu_timer>>   upsample_gpu_timers;
    };
    auto old = std::make_shared<Old_resources>();
    old->downsample_textures         = std::move(downsample_textures);
    old->upsample_textures           = std::move(upsample_textures);
    old->downsample_render_passes    = std::move(downsample_render_passes);
    old->upsample_render_passes      = std::move(upsample_render_passes);
    old->downsample_gpu_timer_labels = std::move(downsample_gpu_timer_labels);
    old->upsample_gpu_timer_labels   = std::move(upsample_gpu_timer_labels);
    old->downsample_gpu_timers       = std::move(downsample_gpu_timers);
    old->upsample_gpu_timers         = std::move(upsample_gpu_timers);
    get_rendergraph().defer_resource(std::move(old));

    level0_width  = width;
    level0_height = height;
    ++m_pyramid_serial;
    if (level0_width < 1 || level0_height < 1) {
        level_widths .clear();
        level_heights.clear();
        publish_pyramid_info(*input_texture);
        return false;
    }

    // Per-level non-mipmapped texture pyramid. Every pass reads from and writes
    // to distinct Texture objects, so no feedback loop UB regardless of the
    // backend's ARB_texture_view support.
    //
    // downsample_textures[k] holds pyramid level k+1 (pyramid starts at half
    // resolution; there is no downsample texture for level 0 which is the
    // input texture itself).
    //
    // upsample_textures[k] holds pyramid level k (the deepest pyramid level
    // is only a downsample destination -- never an upsample target -- so no
    // upsample texture for it).
    int level_width  = level0_width;
    int level_height = level0_height;
    int level        = 0;
    bool is_last_level = false;
    level_widths            .clear();
    level_heights           .clear();
    downsample_source_levels.clear();
    upsample_source_levels  .clear();
    while ((level_width >= 1) && (level_height >= 1)) {
        level_widths .push_back(level_width);
        level_heights.push_back(level_height);
        is_last_level = (level_width == 1) && (level_height == 1);

        // Downsample texture + render pass: only for level > 0
        // (level 0 is the input resolution; downsample starts at half).
        if (level > 0) {
            std::shared_ptr<erhe::graphics::Texture> downsample_level_texture = std::make_shared<erhe::graphics::Texture>(
                m_graphics_device,
                erhe::graphics::Texture_create_info{
                    .device       = m_graphics_device,
                    .usage_mask   =
                        erhe::graphics::Image_usage_flag_bit_mask::color_attachment |
                        erhe::graphics::Image_usage_flag_bit_mask::sampled,
                    .type         = erhe::graphics::Texture_type::texture_2d,
                    .pixelformat  = erhe::dataformat::Format::format_16_vec4_float,
                    .use_mipmaps  = false,
                    .sample_count = 0,
                    .width        = level_width,
                    .height       = level_height,
                    .level_count  = 1,
                    .debug_label  = erhe::utility::Debug_label{fmt::format("{} downsample level {}", get_name(), level)}
                }
            );

            erhe::graphics::Render_pass_descriptor render_pass_descriptor{};
            render_pass_descriptor.color_attachments[0].texture       = downsample_level_texture.get();
            render_pass_descriptor.color_attachments[0].texture_level = 0;
            render_pass_descriptor.color_attachments[0].load_action   = erhe::graphics::Load_action::Dont_care;
            render_pass_descriptor.color_attachments[0].store_action  = erhe::graphics::Store_action::Store;
            render_pass_descriptor.color_attachments[0].usage_before  = erhe::graphics::Image_usage_flag_bit_mask::sampled | erhe::graphics::Image_usage_flag_bit_mask::fragment_shader;
            render_pass_descriptor.color_attachments[0].usage_after   = erhe::graphics::Image_usage_flag_bit_mask::sampled | erhe::graphics::Image_usage_flag_bit_mask::fragment_shader;
            render_pass_descriptor.color_attachments[0].layout_before = erhe::graphics::Image_layout::undefined;
            render_pass_descriptor.color_attachments[0].layout_after  = erhe::graphics::Image_layout::shader_read_only_optimal;
            render_pass_descriptor.render_target_width                = level_width;
            render_pass_descriptor.render_target_height               = level_height;
            render_pass_descriptor.debug_label                        = erhe::utility::Debug_label{fmt::format("{} downsample level {}", get_name(), level)};

            std::unique_ptr<erhe::graphics::Render_pass> render_pass = std::make_unique<erhe::graphics::Render_pass>(m_graphics_device, render_pass_descriptor);
            downsample_gpu_timer_labels.emplace_back(fmt::format("{} downsample {}", get_name(), level));
            downsample_gpu_timers.emplace_back(
                std::make_unique<erhe::graphics::Gpu_timer>(*render_pass.get(), downsample_gpu_timer_labels.back().c_str())
            );
            downsample_render_passes.push_back(std::move(render_pass));
            downsample_textures.push_back(std::move(downsample_level_texture));
        }

        // Upsample texture + render pass: only for levels before the last.
        if (!is_last_level) {
            // Level 0 is the post-processed image (get_producer_output_texture);
            // it is also a copy source, for the MCP render_scene_image readback
            // (scene/scene_image_capture.hpp).
            const uint64_t level0_usage = (level == 0)
                ? static_cast<uint64_t>(erhe::graphics::Image_usage_flag_bit_mask::transfer_src)
                : uint64_t{0};
            std::shared_ptr<erhe::graphics::Texture> upsample_level_texture = std::make_shared<erhe::graphics::Texture>(
                m_graphics_device,
                erhe::graphics::Texture_create_info{
                    .device       = m_graphics_device,
                    .usage_mask   =
                        erhe::graphics::Image_usage_flag_bit_mask::color_attachment |
                        erhe::graphics::Image_usage_flag_bit_mask::sampled          |
                        level0_usage,
                    .type         = erhe::graphics::Texture_type::texture_2d,
                    .pixelformat  = erhe::dataformat::Format::format_16_vec4_float,
                    .use_mipmaps  = false,
                    .sample_count = 0,
                    .width        = level_width,
                    .height       = level_height,
                    .level_count  = 1,
                    .debug_label  = erhe::utility::Debug_label{fmt::format("{} upsample level {}", get_name(), level)}
                }
            );

            erhe::graphics::Render_pass_descriptor render_pass_descriptor{};
            render_pass_descriptor.color_attachments[0].texture       = upsample_level_texture.get();
            render_pass_descriptor.color_attachments[0].texture_level = 0;
            render_pass_descriptor.color_attachments[0].load_action   = erhe::graphics::Load_action::Dont_care;
            render_pass_descriptor.color_attachments[0].store_action  = erhe::graphics::Store_action::Store;
            render_pass_descriptor.color_attachments[0].usage_before  = erhe::graphics::Image_usage_flag_bit_mask::sampled | erhe::graphics::Image_usage_flag_bit_mask::fragment_shader;
            render_pass_descriptor.color_attachments[0].usage_after   = erhe::graphics::Image_usage_flag_bit_mask::sampled | erhe::graphics::Image_usage_flag_bit_mask::fragment_shader;
            render_pass_descriptor.color_attachments[0].layout_before = erhe::graphics::Image_layout::undefined;
            render_pass_descriptor.color_attachments[0].layout_after  = erhe::graphics::Image_layout::shader_read_only_optimal;
            render_pass_descriptor.render_target_width                = level_width;
            render_pass_descriptor.render_target_height               = level_height;
            render_pass_descriptor.debug_label                        = erhe::utility::Debug_label{fmt::format("{} upsample level {}", get_name(), level)};

            std::unique_ptr<erhe::graphics::Render_pass> render_pass = std::make_unique<erhe::graphics::Render_pass>(m_graphics_device, render_pass_descriptor);
            upsample_gpu_timer_labels.emplace_back(fmt::format("{} upsample {}", get_name(), level));
            upsample_gpu_timers.emplace_back(
                std::make_unique<erhe::graphics::Gpu_timer>(*render_pass.get(), upsample_gpu_timer_labels.back().c_str())
            );
            upsample_render_passes.push_back(std::move(render_pass));
            upsample_textures.push_back(std::move(upsample_level_texture));
        }

        if (is_last_level) {
            break;
        }
        level_width  = std::max(1, level_width  / 2);
        level_height = std::max(1, level_height / 2);
        ++level;
    }
    size_t level_count = level_widths.size();
    for (size_t i = 0; i < level_count - 1; ++i) {
        downsample_source_levels.push_back(i);
    }
    for (size_t i = level_count - 1; i > 0; --i) {
        upsample_source_levels.push_back(i);
    }
    publish_pyramid_info(*input_texture);
    update_parameters();
    return true;
}

void Post_processing_node::publish_pyramid_info(const erhe::graphics::Texture& input_texture)
{
    erhe::utility::Thread_roles::assert_render_thread();
    std::lock_guard<std::mutex> lock{m_pyramid_info_mutex};
    m_pyramid_info.level0_width     = level0_width;
    m_pyramid_info.level0_height    = level0_height;
    m_pyramid_info.level_widths     = level_widths;
    m_pyramid_info.level_heights    = level_heights;
    m_pyramid_info.downsample_count = downsample_textures.size();
    m_pyramid_info.upsample_count   = upsample_textures.size();
    m_pyramid_info.input_label      = input_texture.get_debug_label().string_view();
}

void Post_processing_node::get_pyramid_info(Post_processing_pyramid_info& out) const
{
    std::lock_guard<std::mutex> lock{m_pyramid_info_mutex};
    out.level0_width     = m_pyramid_info.level0_width;
    out.level0_height    = m_pyramid_info.level0_height;
    out.level_widths     = m_pyramid_info.level_widths;
    out.level_heights    = m_pyramid_info.level_heights;
    out.downsample_count = m_pyramid_info.downsample_count;
    out.upsample_count   = m_pyramid_info.upsample_count;
    out.input_label      = m_pyramid_info.input_label;
}

void Post_processing_node::update_parameters()
{
    // Prepare parameter buffer
    const erhe::graphics::Sampler&  sampler_linear                = m_post_processing.get_sampler_linear();
    const erhe::graphics::Sampler&  sampler_linear_mipmap_nearest = m_post_processing.get_sampler_linear_mipmap_nearest();
    const std::size_t               entry_size                    = m_post_processing.get_parameter_block().get_size_bytes();
    const Post_processing::Offsets& offsets                       = m_post_processing.get_offsets();

    const std::size_t level_offset_size = erhe::utility::align_offset_power_of_two(
        entry_size,
        m_graphics_device.get_buffer_alignment(m_post_processing.get_parameter_block().get_binding_target())
    );

    const std::shared_ptr<erhe::graphics::Texture> input_texture = get_consumer_input_texture(erhe::rendergraph::Rendergraph_node_key::viewport_texture);
    ERHE_VERIFY(input_texture);

    // The shader samples s_input / s_downsample / s_upsample / s_downsample_dst
    // through combined_image_sampler bindings, not through these UBO handles,
    // so the concrete texture identity here doesn't actually affect rendering.
    // Keep the fields populated (backends that only support bindless would
    // otherwise see zero handles) by using a representative per-role texture.
    const erhe::graphics::Texture& downsample_handle_texture =
        !downsample_textures.empty() ? *downsample_textures.front() : *input_texture;
    const erhe::graphics::Texture& upsample_handle_texture =
        !upsample_textures.empty() ? *upsample_textures.front() : *input_texture;
    const uint64_t input_handle      = m_graphics_device.get_handle(*input_texture.get(),   sampler_linear);
    const uint64_t downsample_handle = m_graphics_device.get_handle(downsample_handle_texture, sampler_linear_mipmap_nearest);
    const uint64_t upsample_handle   = m_graphics_device.get_handle(upsample_handle_texture,   sampler_linear_mipmap_nearest);
    const uint32_t input_texture_handle[2] = {
        static_cast<uint32_t>((input_handle & 0xffffffffu)),
        static_cast<uint32_t>(input_handle >> 32u)
    };
    const uint32_t downsample_texture_handle[2] = {
        static_cast<uint32_t>((downsample_handle & 0xffffffffu)),
        static_cast<uint32_t>(downsample_handle >> 32u)
    };
    const uint32_t upsample_texture_handle[2] = {
        static_cast<uint32_t>((upsample_handle & 0xffffffffu)),
        static_cast<uint32_t>(upsample_handle >> 32u)
    };
    const std::span<const uint32_t> input_texture_handle_cpu_data     {&input_texture_handle     [0], 2};
    const std::span<const uint32_t> downsample_texture_handle_cpu_data{&downsample_texture_handle[0], 2};
    const std::span<const uint32_t> upsample_texture_handle_cpu_data  {&upsample_texture_handle  [0], 2};

    const size_t      level_count = level_widths.size();
    const std::size_t byte_count  = level_offset_size * level_count;

    // The frame's copy of the parameters. Its per-level weights apply when
    // they were edited for this pyramid; otherwise (never edited, or the
    // pyramid was rebuilt for a new size since) the curve gives them.
    const Post_processing_parameters& frame_parameters = get_render_parameters();
    const float                       output_peak      = get_render_output_peak();
    if (frame_parameters.weights.size() == level_count) {
        m_render_weights.assign(frame_parameters.weights.begin(), frame_parameters.weights.end());
    } else {
        compute_post_processing_weights(frame_parameters, level_count, m_render_weights);
    }

    // Any prior range is left in closed+released state by the previous
    // call, so the rvalue temporary that receives those fields via
    // move-assign exchange destructs safely.
    parameter_buffer_range = m_post_processing.get_parameter_buffer_client().acquire(
        erhe::graphics::Ring_buffer_usage::CPU_write,
        byte_count
    );
    const std::span<std::byte> gpu_data   = parameter_buffer_range.get_span();
    const std::size_t          word_count = byte_count / sizeof(float);
    const std::span<float>     float_data{reinterpret_cast<float*   >(gpu_data.data()), word_count};
    const std::span<uint32_t>  uint_data {reinterpret_cast<uint32_t*>(gpu_data.data()), word_count};

    std::size_t write_offset = 0;
    for (size_t source_level = 0, end = level_count; source_level < end; ++source_level) {
        using erhe::graphics::write;
        float texel_scale[2] = {
            1.0f / static_cast<float>(level_widths.at(source_level)),
            1.0f / static_cast<float>(level_heights.at(source_level))
        };
        write<uint32_t>(uint_data,  write_offset + offsets.input_texture,         input_texture_handle_cpu_data);
        write<uint32_t>(uint_data,  write_offset + offsets.downsample_texture,    downsample_texture_handle_cpu_data);
        write<uint32_t>(uint_data,  write_offset + offsets.upsample_texture,      upsample_texture_handle_cpu_data);
        write<float   >(float_data, write_offset + offsets.texel_scale,           std::span<float>{&texel_scale[0], 2});
        write<float   >(float_data, write_offset + offsets.source_lod,            static_cast<float>(source_level));
        write<float   >(float_data, write_offset + offsets.level_count,           static_cast<float>(level_count));
        write<float   >(float_data, write_offset + offsets.upsample_radius,       frame_parameters.upsample_radius);
        write<float   >(float_data, write_offset + offsets.mix_weight,            m_render_weights.at(source_level));
        write<float   >(float_data, write_offset + offsets.tonemap_luminance_max, frame_parameters.tonemap_luminance_max);
        write<float   >(float_data, write_offset + offsets.tonemap_alpha,         frame_parameters.tonemap_alpha);
        write<float   >(float_data, write_offset + offsets.output_peak,           output_peak);
        write_offset += level_offset_size;
    }
    parameter_buffer_range.bytes_written(byte_count);
    parameter_buffer_range.close();
    parameter_buffer_range.release();
}

void Post_processing_node::viewport_toolbar()
{
    // TODO Fix ImGui::Checkbox("Post Processing", &m_enabled);
}

auto Post_processing_node::get_producer_output_texture(const int key, int) const -> std::shared_ptr<erhe::graphics::Texture>
{
    if (
        (key == erhe::rendergraph::Rendergraph_node_key::viewport_texture) ||
        (key == erhe::rendergraph::Rendergraph_node_key::wildcard)
    ) {
        if (upsample_textures.empty()) {
            return {};
        }
        // upsample_textures[0] is pyramid level 0 = full resolution, written
        // by the last upsample pass. This is the post-processed image.
        return upsample_textures.front();
    }

    return {};
}

void Post_processing_node::pre_execute_rendergraph_node(erhe::graphics::Command_buffer& command_buffer)
{
    static_cast<void>(command_buffer);
    // The pyramid follows the input size before the frame's pipeline batch. No notification reaches the node for a
    // lowpass edit or a stage reload, so the request key is compared here; it requests on a change only.
    if (update_size() && (m_post_processing.get_pipeline_request_key(*this) != m_requested_pipeline_key)) {
        m_post_processing.add_pipeline_requester(*this);
    }
}

void Post_processing_node::request_render_pipelines(erhe::scene_renderer::Render_pipeline_batch& batch)
{
    // No shader variants: the walk pass alone adds the pipelines.
    if (batch.get_request_pass() == erhe::scene_renderer::Pipeline_request_pass::collect) {
        return;
    }
    m_post_processing.request_pipelines(*this, batch);
    m_requested_pipeline_key = m_post_processing.get_pipeline_request_key(*this);
}

void Post_processing_node::execute_rendergraph_node(erhe::graphics::Command_buffer& command_buffer)
{
    ERHE_PROFILE_FUNCTION();
    erhe::graphics::Scoped_gpu_zone gpu_zone{command_buffer, "Post_processing"};

    // The producer of the input texture executed before this node and sized
    // it for this frame; the pyramid follows it here, in the render phase.
    if (!update_size()) {
        return; // not connected, or an empty input
    }
    ERHE_VERIFY(is_sized_for_input());

    if (downsample_textures.empty() || upsample_textures.empty()) {
        return;
    }

    // Input texture may have changed
    update_parameters();

    m_post_processing.post_process(*this, command_buffer);
}

/// //////////////////////////////////////////
/// //////////////////////////////////////////

auto Post_processing::make_program(
    erhe::graphics::Device& graphics_device,
    const char*             name,
    const std::string&      fs_path,
    const unsigned int      flags
) -> erhe::graphics::Shader_stages_create_info
{
    ERHE_PROFILE_FUNCTION();

    std::vector<erhe::graphics::Shader_stage_extension> extensions;
    std::vector<std::pair<std::string, std::string>>    defines;
    if (flags & flag_first_pass       ) { defines.push_back({"FIRST_PASS", "1"}); }
    if (flags & flag_last_pass        ) { defines.push_back({"LAST_PASS",  "1"}); }
    if (flags & flag_source_input     ) { defines.push_back({"SOURCE", "s_input"}); }
    if (flags & flag_source_downsample) { defines.push_back({"SOURCE", "s_downsample"}); }
    if (flags & flag_source_upsample  ) { defines.push_back({"SOURCE", "s_upsample"}); }
    if (graphics_device.get_info().coordinate_conventions.framebuffer_origin == erhe::math::Framebuffer_origin::top_left) {
        defines.push_back({"FRAMEBUFFER_TOP_LEFT", "1"});
    }

    return
        erhe::graphics::Shader_stages_create_info{
            .name                = name,
            .defines             = defines,
            .extensions          = extensions,
            .interface_blocks    = { &m_parameter_block },
            .fragment_outputs    = &m_fragment_outputs,
            .shaders = {
                { erhe::graphics::Shader_type::vertex_shader,   m_shader_path / std::filesystem::path{"post_processing.vert"}},
                { erhe::graphics::Shader_type::fragment_shader, m_shader_path / fs_path }
            },
            .extra_include_paths = {
                erhe::file::get_resource_path("res/shaders"),
                erhe::file::get_resource_path("res/editor/shaders")
            },
            .bind_group_layout     = &m_bind_group_layout
        };
}

Post_processing::Post_processing(
    erhe::graphics::Device&         d,
    erhe::graphics::Command_buffer& init_command_buffer,
    App_context&                    app_context,
    erhe::task::Parallel_batch&     startup_builds
)
    : m_context         {app_context}
    , m_fragment_outputs{erhe::graphics::Fragment_output{.name = "out_color", .type = erhe::graphics::Glsl_type::float_vec4, .location = 0}}
    , m_dummy_texture   {d.create_dummy_texture(init_command_buffer, erhe::dataformat::Format::format_16_vec4_float)}
    , m_sampler_linear{
        d,
        erhe::graphics::Sampler_create_info{
            .min_filter   = erhe::graphics::Filter::linear,
            .mag_filter   = erhe::graphics::Filter::linear,
            .mipmap_mode  = erhe::graphics::Sampler_mipmap_mode::not_mipmapped,
            .address_mode = { erhe::graphics::Sampler_address_mode::clamp_to_edge, erhe::graphics::Sampler_address_mode::clamp_to_edge, erhe::graphics::Sampler_address_mode::clamp_to_edge },
            .debug_label  = "linear"
        }
    }
    , m_sampler_linear_mipmap_nearest{
        d,
        erhe::graphics::Sampler_create_info{
            .min_filter   = erhe::graphics::Filter::linear,
            .mag_filter   = erhe::graphics::Filter::linear,
            .mipmap_mode  = erhe::graphics::Sampler_mipmap_mode::nearest,
            .address_mode = { erhe::graphics::Sampler_address_mode::clamp_to_edge, erhe::graphics::Sampler_address_mode::clamp_to_edge, erhe::graphics::Sampler_address_mode::clamp_to_edge },
            .debug_label  = "linear_mipmap_nearest"
        }
    }
    , m_parameter_block   {d, "post_processing", 0, erhe::graphics::Shader_resource::Type::uniform_block}
    , m_bind_group_layout{
        d,
        erhe::graphics::Bind_group_layout_create_info{
            .bindings = {
                // post_processing.texel_scale read in the downsample/upsample fragment shaders.
                {.binding_point = 0, .type = erhe::graphics::Binding_type::uniform_buffer, .stage_flags = erhe::graphics::Shader_stage_flags::fragment},
                // s_input / s_downsample / s_upsample are scalar named samplers
                // bound via Render_command_encoder::set_sampled_image() before
                // each draw. Declared on the bind group layout so the backend
                // knows which Sampler_aspect to use, the Vulkan pipeline
                // layout has matching descriptor slots, and the shader
                // preamble gets the uniform sampler2D declarations.
                {
                    .binding_point   = s_input_texture,
                    .type            = erhe::graphics::Binding_type::combined_image_sampler,
                    .sampler_aspect  = erhe::graphics::Sampler_aspect::color,
                    .name            = "s_input",
                    .glsl_type       = erhe::graphics::Glsl_type::sampler_2d,
                    .is_texture_heap = false,
                    .stage_flags     = erhe::graphics::Shader_stage_flags::fragment
                },
                {
                    .binding_point   = s_downsample_texture,
                    .type            = erhe::graphics::Binding_type::combined_image_sampler,
                    .sampler_aspect  = erhe::graphics::Sampler_aspect::color,
                    .name            = "s_downsample",
                    .glsl_type       = erhe::graphics::Glsl_type::sampler_2d,
                    .is_texture_heap = false,
                    .stage_flags     = erhe::graphics::Shader_stage_flags::fragment
                },
                {
                    .binding_point   = s_upsample_texture,
                    .type            = erhe::graphics::Binding_type::combined_image_sampler,
                    .sampler_aspect  = erhe::graphics::Sampler_aspect::color,
                    .name            = "s_upsample",
                    .glsl_type       = erhe::graphics::Glsl_type::sampler_2d,
                    .is_texture_heap = false,
                    .stage_flags     = erhe::graphics::Shader_stage_flags::fragment
                },
                {
                    .binding_point   = s_downsample_dst_texture,
                    .type            = erhe::graphics::Binding_type::combined_image_sampler,
                    .sampler_aspect  = erhe::graphics::Sampler_aspect::color,
                    .name            = "s_downsample_dst",
                    .glsl_type       = erhe::graphics::Glsl_type::sampler_2d,
                    .is_texture_heap = false,
                    .stage_flags     = erhe::graphics::Shader_stage_flags::fragment
                }
            },
            .debug_label = "Post processing"
        }
    }
    , m_parameter_buffer_client{
        d,
        m_parameter_block.get_binding_target(),
        "post_processing_parameters",
        m_parameter_block.get_binding_point()
    }
    , m_offsets           {m_parameter_block}
    , m_shader_path{erhe::file::get_resource_path("res/editor/shaders")}
    , m_shader_stages{
        .downsample_with_lowpass_input {d, "downsample_with_lowpass_input-not_loaded"},
        .downsample_with_lowpass       {d, "downsample_with_lowpass-not_loaded"},
        .downsample                    {d, "downsample-not_loaded"},
        .upsample_first                {d, "upsample_first-not_loaded"},
        .upsample                      {d, "upsample-not_loaded"},
        .upsample_last                 {d, "upsample_last-not_loaded"}
    }
    , m_pipelines{
        .downsample_with_lowpass_input = erhe::graphics::Base_render_pipeline{
            d, erhe::graphics::Base_render_pipeline_create_info{
                .debug_label    = erhe::utility::Debug_label{"Downsample with Lowpass from input"},
                .input_assembly = erhe::graphics::Input_assembly_state::triangle_strip,
                .rasterization  = erhe::graphics::Rasterization_state::cull_mode_none,
                .depth_stencil  = erhe::graphics::Depth_stencil_state::depth_test_disabled_stencil_test_disabled
            }
        },
        .downsample_with_lowpass = erhe::graphics::Base_render_pipeline{
            d, erhe::graphics::Base_render_pipeline_create_info{
                .debug_label    = erhe::utility::Debug_label{"Downsample with Lowpass"},
                .input_assembly = erhe::graphics::Input_assembly_state::triangle,
                .rasterization  = erhe::graphics::Rasterization_state::cull_mode_none,
                .depth_stencil  = erhe::graphics::Depth_stencil_state::depth_test_disabled_stencil_test_disabled
            }
        },
        .downsample = erhe::graphics::Base_render_pipeline{
            d, erhe::graphics::Base_render_pipeline_create_info{
                .debug_label    = erhe::utility::Debug_label{"Post Processing Downsample"},
                .input_assembly = erhe::graphics::Input_assembly_state::triangle,
                .rasterization  = erhe::graphics::Rasterization_state::cull_mode_none,
                .depth_stencil  = erhe::graphics::Depth_stencil_state::depth_test_disabled_stencil_test_disabled
            }
        },
        .upsample_first = erhe::graphics::Base_render_pipeline{
            d, erhe::graphics::Base_render_pipeline_create_info{
                .debug_label    = erhe::utility::Debug_label{"Post Processing Upsample first"},
                .input_assembly = erhe::graphics::Input_assembly_state::triangle,
                .rasterization  = erhe::graphics::Rasterization_state::cull_mode_none,
                .depth_stencil  = erhe::graphics::Depth_stencil_state::depth_test_disabled_stencil_test_disabled
            }
        },
        .upsample = erhe::graphics::Base_render_pipeline{
            d, erhe::graphics::Base_render_pipeline_create_info{
                .debug_label    = erhe::utility::Debug_label{"Post Processing Upsample"},
                .input_assembly = erhe::graphics::Input_assembly_state::triangle,
                .rasterization  = erhe::graphics::Rasterization_state::cull_mode_none,
                .depth_stencil  = erhe::graphics::Depth_stencil_state::depth_test_disabled_stencil_test_disabled
            }
        },
        .upsample_last = erhe::graphics::Base_render_pipeline{
            d, erhe::graphics::Base_render_pipeline_create_info{
                .debug_label    = erhe::utility::Debug_label{"Post Processing Upsample last"},
                .input_assembly = erhe::graphics::Input_assembly_state::triangle,
                .rasterization  = erhe::graphics::Rasterization_state::cull_mode_none,
                .depth_stencil  = erhe::graphics::Depth_stencil_state::depth_test_disabled_stencil_test_disabled
            }
        }
    }
    , m_overlay_copy_bind_group_layout{
        d,
        erhe::graphics::Bind_group_layout_create_info{
            .bindings = {
                {
                    .binding_point   = 0,
                    .type            = erhe::graphics::Binding_type::combined_image_sampler,
                    .sampler_aspect  = erhe::graphics::Sampler_aspect::color,
                    .name            = "s_input",
                    .glsl_type       = erhe::graphics::Glsl_type::sampler_2d,
                    .is_texture_heap = false,
                    .stage_flags     = erhe::graphics::Shader_stage_flags::fragment
                }
            },
            .debug_label       = "Overlay copy",
            .uses_texture_heap = false
        }
    }
    , m_overlay_copy_shader{d, "overlay_copy-not_loaded"}
    , m_overlay_copy_pipeline{
        d,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label    = erhe::utility::Debug_label{"Overlay copy"},
            .input_assembly = erhe::graphics::Input_assembly_state::triangle,
            .rasterization  = erhe::graphics::Rasterization_state::cull_mode_none,
            .depth_stencil  = erhe::graphics::Depth_stencil_state::depth_test_disabled_stencil_test_disabled
        }
    }
{
    const auto add_program = [&d, &startup_builds](erhe::graphics::Reloadable_shader_stages& program, erhe::graphics::Shader_stages_create_info&& create_info) {
        program.create_info = std::move(create_info);
        startup_builds.add(
            [&d, &program]() { program.shader_stages.reload(erhe::graphics::build_shader_stages(d, program.create_info)); },
            [&d, &program]() { d.get_shader_monitor().add(program); }
        );
    };
    add_program(m_shader_stages.downsample_with_lowpass_input, make_program(d, "downsample_lowpass", "downsample_lowpass.frag", flag_source_input));
    add_program(m_shader_stages.downsample_with_lowpass,       make_program(d, "downsample_lowpass", "downsample_lowpass.frag", flag_source_downsample));
    add_program(m_shader_stages.downsample,                    make_program(d, "downsample",         "downsample.frag",         flag_source_downsample));
    add_program(m_shader_stages.upsample_first,                make_program(d, "upsample",           "upsample.frag",           flag_first_pass | flag_source_downsample));
    add_program(m_shader_stages.upsample,                      make_program(d, "upsample",           "upsample.frag",           flag_source_upsample));
    add_program(m_shader_stages.upsample_last,                 make_program(d, "upsample",           "upsample.frag",           flag_last_pass | flag_source_upsample));
    add_program(
        m_overlay_copy_shader,
        erhe::graphics::Shader_stages_create_info{
            .name                = "overlay_copy",
            .defines             =
                (d.get_info().coordinate_conventions.framebuffer_origin == erhe::math::Framebuffer_origin::top_left)
                    ? std::vector<std::pair<std::string, std::string>>{ {"FRAMEBUFFER_TOP_LEFT", "1"} }
                    : std::vector<std::pair<std::string, std::string>>{},
            .fragment_outputs    = &m_fragment_outputs,
            .shaders = {
                { erhe::graphics::Shader_type::vertex_shader,   m_shader_path / std::filesystem::path{"post_processing.vert"} },
                { erhe::graphics::Shader_type::fragment_shader, m_shader_path / std::filesystem::path{"overlay_copy.frag"} }
            },
            .extra_include_paths = {
                erhe::file::get_resource_path("res/shaders"),
                erhe::file::get_resource_path("res/editor/shaders")
            },
            .bind_group_layout   = &m_overlay_copy_bind_group_layout
        }
    );

    m_texture_heap = std::make_unique<erhe::graphics::Texture_heap>(
        d,
        *m_dummy_texture.get(),
        m_sampler_linear,
        &m_bind_group_layout
    );
}

Post_processing::~Post_processing() noexcept = default;

auto Post_processing::create_node(
    erhe::graphics::Device&         graphics_device,
    erhe::rendergraph::Rendergraph& rendergraph,
    const Post_processing_output    output,
    erhe::utility::Debug_label      debug_label
) -> std::shared_ptr<Post_processing_node>
{
    std::shared_ptr<Post_processing_node> new_node = erhe::rendergraph::make_rendergraph_node<Post_processing_node>(graphics_device, rendergraph, *this, output, debug_label);
    m_nodes.push_back(new_node);
    return new_node;
}

void Post_processing::set_window_hdr_headroom(const float hdr_headroom)
{
    const std::lock_guard<std::mutex> lock{m_window_hdr_headroom_mutex};
    m_window_hdr_headroom = std::max(1.0f, hdr_headroom);
}

auto Post_processing::get_window_output_peak(const erhe::graphics::Output_transfer output_transfer) const -> float
{
    const bool hdr_swapchain =
        (output_transfer == erhe::graphics::Output_transfer::extended_linear) ||
        (output_transfer == erhe::graphics::Output_transfer::pq);
    if (!hdr_swapchain) {
        return 1.0f;
    }
    const std::lock_guard<std::mutex> lock{m_window_hdr_headroom_mutex};
    return m_window_hdr_headroom;
}

auto Post_processing::get_nodes() -> const std::vector<std::shared_ptr<Post_processing_node>>&
{
    return m_nodes;
}

/// //////////////////////////////////////////
/// //////////////////////////////////////////

void Post_processing::post_process(Post_processing_node& node, erhe::graphics::Command_buffer& command_buffer)
{
    erhe::graphics::Scoped_debug_group outer_debug_group{command_buffer, "post_process"};

    const std::shared_ptr<erhe::graphics::Texture> input_texture = node.get_consumer_input_texture(erhe::rendergraph::Rendergraph_node_key::viewport_texture);
    ERHE_VERIFY(input_texture);

    // log_post_processing->trace(
    //     "post_process input='{}' {}x{} downsample_levels={} upsample_levels={}",
    //     input_texture->get_debug_label().string_view(),
    //     input_texture->get_width(), input_texture->get_height(),
    //     node.downsample_textures.size(),
    //     node.upsample_textures.size()
    // );

    const std::size_t level_offset_size = erhe::utility::align_offset_power_of_two(
        m_parameter_block.get_size_bytes(),
        m_context.graphics_device->get_buffer_alignment(m_parameter_block.get_binding_target())
    );

    erhe::graphics::Ring_buffer* const parameter_ring_buffer = node.parameter_buffer_range.get_buffer();
    ERHE_VERIFY(parameter_ring_buffer != nullptr);
    erhe::graphics::Buffer* const parameter_buffer = parameter_ring_buffer->get_buffer();
    ERHE_VERIFY(parameter_buffer != nullptr);
    const std::size_t parameter_range_base_offset = node.parameter_buffer_range.get_byte_start_offset_in_buffer();

    m_texture_heap->reset_heap(command_buffer);

    // Downsample passes. Each pass reads pyramid level source_level and
    // writes pyramid level source_level+1 into its own dedicated texture:
    // - source_level == 0: reads input_texture, writes downsample_textures[0].
    // - source_level >  0: reads downsample_textures[source_level-1], writes
    //   downsample_textures[source_level]. Read source and write target are
    //   distinct Texture objects, so no feedback-loop UB.
    erhe::graphics::Render_pass* previous_render_pass = nullptr;
    for (const size_t source_level : node.downsample_source_levels) {
        erhe::graphics::Scoped_debug_group inner_debug_group{command_buffer, "downsample"};

        const size_t                 destination_level = source_level + 1;
        erhe::graphics::Render_pass* render_pass       = node.downsample_render_passes.at(destination_level - 1).get();
        const unsigned int           binding_point     = m_parameter_block.get_binding_point();

        erhe::graphics::Render_command_encoder encoder = m_context.graphics_device->make_render_command_encoder(command_buffer);
        erhe::graphics::Scoped_render_pass scoped_render_pass{*render_pass, command_buffer, previous_render_pass, nullptr};
        previous_render_pass = render_pass;

        encoder.set_bind_group_layout(&m_bind_group_layout);
        encoder.set_buffer(
            m_parameter_block.get_binding_target(),
            parameter_buffer,
            parameter_range_base_offset + source_level * level_offset_size,
            m_parameter_block.get_size_bytes(),
            binding_point
        );
        {
            erhe::graphics::Render_pipeline_variant_arguments arguments{};
            erhe::graphics::Base_render_pipeline& pipeline = get_downsample_pipeline(node, source_level, arguments);
            erhe::graphics::Render_pipeline* p = pipeline.get_pipeline_for(arguments);
            if (p != nullptr) {
                encoder.set_render_pipeline(*p);
            }
        }
        m_texture_heap->bind(encoder);
        encoder.set_sampled_image(s_input_texture, *input_texture, m_sampler_linear);
        // source_level == 0 reads from s_input via SOURCE; s_downsample is
        // unused. Otherwise read the previous pyramid level's dedicated texture.
        if (source_level == 0) {
            encoder.set_sampled_image(s_downsample_texture, *m_dummy_texture, m_sampler_linear);
        } else {
            encoder.set_sampled_image(s_downsample_texture, *node.downsample_textures.at(source_level - 1), m_sampler_linear);
        }
        // s_upsample and s_downsample_dst are never read by downsample shaders.
        encoder.set_sampled_image(s_upsample_texture,       *m_dummy_texture, m_sampler_linear);
        encoder.set_sampled_image(s_downsample_dst_texture, *m_dummy_texture, m_sampler_linear);
        {
            const int w = render_pass->get_render_target_width();
            const int h = render_pass->get_render_target_height();
            encoder.set_viewport_rect(0, 0, w, h);
            encoder.set_scissor_rect(0, 0, w, h);
        }
        encoder.draw_primitives(erhe::graphics::Primitive_type::triangle, 0, 3);
    }

    // Upsample passes. Each pass reads two pyramid levels and writes one:
    // - curr: the destination-level content, bound to s_downsample_dst (or
    //   s_input for the final pass that writes pyramid level 0).
    // - SOURCE: the source-level content, bound to s_downsample (first pass,
    //   which has no upsample predecessor to read from) or s_upsample
    //   (later passes, which read the previous upsample iteration's output).
    // Render target and sampled textures are always distinct Texture objects
    // so no feedback-loop UB.
    for (const size_t source_level : node.upsample_source_levels) {
        erhe::graphics::Scoped_debug_group inner_debug_group{command_buffer, "upsample"};
        const size_t destination_level = source_level - 1;
        erhe::graphics::Render_pass* render_pass = node.upsample_render_passes.at(destination_level).get();
        const unsigned int binding_point = m_parameter_block.get_binding_point();

        erhe::graphics::Render_command_encoder encoder = m_context.graphics_device->make_render_command_encoder(command_buffer);
        erhe::graphics::Scoped_render_pass scoped_render_pass{*render_pass, command_buffer, previous_render_pass, nullptr};
        previous_render_pass = render_pass;

        encoder.set_bind_group_layout(&m_bind_group_layout);
        const bool is_first_upsample_pass = (source_level == node.upsample_source_levels.front());
        const bool is_last_upsample_pass  = (source_level == node.upsample_source_levels.back());
        {
            erhe::graphics::Render_pipeline_variant_arguments arguments{};
            erhe::graphics::Base_render_pipeline& pipeline = get_upsample_pipeline(node, source_level, arguments);
            erhe::graphics::Render_pipeline* p = pipeline.get_pipeline_for(arguments);
            if (p != nullptr) {
                encoder.set_render_pipeline(*p);
            }
        }

        m_texture_heap->bind(encoder);
        encoder.set_sampled_image(s_input_texture, *input_texture, m_sampler_linear);

        // s_downsample is only read by the first upsample pass (as SOURCE),
        // where it reads pyramid level source_level = downsample_textures[source_level - 1].
        if (is_first_upsample_pass) {
            encoder.set_sampled_image(s_downsample_texture, *node.downsample_textures.at(source_level - 1), m_sampler_linear);
        } else {
            encoder.set_sampled_image(s_downsample_texture, *m_dummy_texture, m_sampler_linear);
        }

        // s_upsample is read by every upsample pass except the first as SOURCE.
        // It points to the previous iteration's output = upsample_textures[source_level].
        if (is_first_upsample_pass) {
            encoder.set_sampled_image(s_upsample_texture, *m_dummy_texture, m_sampler_linear);
        } else {
            encoder.set_sampled_image(s_upsample_texture, *node.upsample_textures.at(source_level), m_sampler_linear);
        }

        // s_downsample_dst is read by every upsample pass except the last as curr.
        // It holds pyramid level destination_level = downsample_textures[destination_level - 1]
        // = downsample_textures[source_level - 2].
        if (is_last_upsample_pass) {
            encoder.set_sampled_image(s_downsample_dst_texture, *m_dummy_texture, m_sampler_linear);
        } else {
            encoder.set_sampled_image(s_downsample_dst_texture, *node.downsample_textures.at(source_level - 2), m_sampler_linear);
        }

        const int render_pass_width  = render_pass->get_render_target_width();
        const int render_pass_height = render_pass->get_render_target_height();
        ERHE_VERIFY(render_pass_width  == node.level_widths .at(destination_level));
        ERHE_VERIFY(render_pass_height == node.level_heights.at(destination_level));
        encoder.set_buffer(
            m_parameter_block.get_binding_target(),
            parameter_buffer,
            parameter_range_base_offset + source_level * level_offset_size,
            m_parameter_block.get_size_bytes(),
            binding_point
        );
        encoder.set_viewport_rect(0, 0, render_pass_width, render_pass_height);
        encoder.set_scissor_rect(0, 0, render_pass_width, render_pass_height);
        encoder.draw_primitives(erhe::graphics::Primitive_type::triangle, 0, 3);
    }

    m_texture_heap->unbind(command_buffer);
}

auto Post_processing::get_downsample_pipeline(
    const Post_processing_node&                        node,
    const std::size_t                                  source_level,
    erhe::graphics::Render_pipeline_variant_arguments& arguments
) -> erhe::graphics::Base_render_pipeline&
{
    const erhe::scene_renderer::Vertex_input_entry& empty_vertex_input = m_context.mesh_memory->get_empty_vertex_input();
    const bool is_first_downsample_pass = (source_level == 0);
    const bool use_lowpass = !is_first_downsample_pass && (source_level < static_cast<std::size_t>(std::max(0, node.get_render_parameters().lowpass_count)));
    arguments = erhe::graphics::Render_pipeline_variant_arguments{
        .render_pass_desc = &node.downsample_render_passes.at(source_level)->get_descriptor(),
        .shader_stages    =
            is_first_downsample_pass ? &m_shader_stages.downsample_with_lowpass_input.shader_stages :
            use_lowpass              ? &m_shader_stages.downsample_with_lowpass.shader_stages :
                                       &m_shader_stages.downsample.shader_stages,
        .vertex_input     = empty_vertex_input.vertex_input.get(),
        .vertex_format    = &empty_vertex_input.vertex_format
    };
    return
        is_first_downsample_pass ? m_pipelines.downsample_with_lowpass_input :
        use_lowpass              ? m_pipelines.downsample_with_lowpass :
                                   m_pipelines.downsample;
}

auto Post_processing::get_upsample_pipeline(
    const Post_processing_node&                        node,
    const std::size_t                                  source_level,
    erhe::graphics::Render_pipeline_variant_arguments& arguments
) -> erhe::graphics::Base_render_pipeline&
{
    const erhe::scene_renderer::Vertex_input_entry& empty_vertex_input = m_context.mesh_memory->get_empty_vertex_input();
    const bool is_first_upsample_pass = (source_level == node.upsample_source_levels.front());
    const bool is_last_upsample_pass  = (source_level == node.upsample_source_levels.back());
    arguments = erhe::graphics::Render_pipeline_variant_arguments{
        .render_pass_desc = &node.upsample_render_passes.at(source_level - 1)->get_descriptor(),
        .shader_stages    =
            is_first_upsample_pass ? &m_shader_stages.upsample_first.shader_stages :
            is_last_upsample_pass  ? &m_shader_stages.upsample_last.shader_stages  :
                                     &m_shader_stages.upsample.shader_stages,
        .vertex_input     = empty_vertex_input.vertex_input.get(),
        .vertex_format    = &empty_vertex_input.vertex_format
    };
    return
        is_first_upsample_pass ? m_pipelines.upsample_first :
        is_last_upsample_pass  ? m_pipelines.upsample_last  :
                                 m_pipelines.upsample;
}

auto Post_processing::get_overlay_copy_arguments(const erhe::graphics::Render_pass& render_pass) const -> erhe::graphics::Render_pipeline_variant_arguments
{
    const erhe::scene_renderer::Vertex_input_entry& empty_vertex_input = m_context.mesh_memory->get_empty_vertex_input();
    return erhe::graphics::Render_pipeline_variant_arguments{
        .render_pass_desc = &render_pass.get_descriptor(),
        .shader_stages    = &m_overlay_copy_shader.shader_stages,
        .vertex_input     = empty_vertex_input.vertex_input.get(),
        .vertex_format    = &empty_vertex_input.vertex_format
    };
}

void Post_processing::add_pipeline_requester(Post_processing_node& node)
{
    erhe::utility::Thread_roles::assert_render_thread();
    if (m_context.frame_pipeline_batch != nullptr) {
        m_context.frame_pipeline_batch->add_requester(node);
    }
}

auto Post_processing::get_pipeline_request_key(const Post_processing_node& node) const -> uint64_t
{
    uint64_t v = erhe::hash::hash(node.get_pyramid_serial());
    v = erhe::hash::hash(static_cast<uint64_t>(std::max(0, node.get_render_parameters().lowpass_count)), v);
    for (const erhe::graphics::Reloadable_shader_stages* const stages : {
        &m_shader_stages.downsample_with_lowpass_input, &m_shader_stages.downsample_with_lowpass, &m_shader_stages.downsample,
        &m_shader_stages.upsample_first, &m_shader_stages.upsample, &m_shader_stages.upsample_last
    }) {
        v = erhe::hash::hash(stages->shader_stages.get_reload_serial(), v);
    }
    return v;
}

void Post_processing::request_pipelines(const Post_processing_node& node, erhe::scene_renderer::Render_pipeline_batch& batch)
{
    ERHE_PROFILE_FUNCTION();
    erhe::utility::Thread_roles::assert_render_thread();
    // The gates execute_rendergraph_node() draws under.
    if (!node.is_sized_for_input() || node.downsample_textures.empty() || node.upsample_textures.empty()) {
        return;
    }
    erhe::graphics::Render_pipeline_variant_arguments arguments{};
    for (const std::size_t source_level : node.downsample_source_levels) {
        erhe::graphics::Base_render_pipeline& pipeline = get_downsample_pipeline(node, source_level, arguments);
        batch.add(pipeline, arguments);
    }
    for (const std::size_t source_level : node.upsample_source_levels) {
        erhe::graphics::Base_render_pipeline& pipeline = get_upsample_pipeline(node, source_level, arguments);
        batch.add(pipeline, arguments);
    }
}

void Post_processing::request_overlay_copy_pipeline(const erhe::graphics::Render_pass& render_pass, erhe::scene_renderer::Render_pipeline_batch& batch)
{
    batch.add(m_overlay_copy_pipeline, get_overlay_copy_arguments(render_pass));
}

void Post_processing::composite_input(
    erhe::graphics::Render_command_encoder& encoder,
    const erhe::graphics::Render_pass&      render_pass,
    const erhe::graphics::Texture&          input_texture)
{
    erhe::graphics::Render_pipeline* pipeline = m_overlay_copy_pipeline.get_pipeline_for(get_overlay_copy_arguments(render_pass));
    if (pipeline == nullptr) {
        return;
    }

    const int w = render_pass.get_render_target_width();
    const int h = render_pass.get_render_target_height();
    // The bind group layout first: binding the pipeline writes the draw id
    // push constant through the active layout on devices that emulate
    // multi-draw indirect.
    encoder.set_bind_group_layout(&m_overlay_copy_bind_group_layout);
    encoder.set_render_pipeline(*pipeline);
    encoder.set_sampled_image(0, input_texture, m_sampler_linear);
    encoder.set_viewport_rect(0, 0, w, h);
    encoder.set_scissor_rect (0, 0, w, h);
    encoder.draw_primitives(erhe::graphics::Primitive_type::triangle, 0, 3);
}

}

// DOWNSAMPLING - OUR SOLUTION
//
// - Custom hand-crafted 36-texel downsample (13 bilinear fetches)
// - Created by a weighted average of one-pixel shifts of
// - Intitivel, the overlapping further breaks the grid nature of pyramid approaches
// - works better than comparaeble-sized filters
// - Eliminates the pulsating artifacts anmd temporal stability issues
//
// +---+---+---+---+---+---+      Color weight  Instances         Sample weights
// |   |   |   |   |   |   |  1 : 0.125 = 1/8   1, a, b, M = 4    1,2,3,4 =  1/32    * 4 =  4/32
// +---1---+---a---+---2---+  2 : 0.125 = 1/8   a, b, M, c = 4    a,b,c,d =  2/32    * 4 =  8/32
// |   |   |   |   |   |   |  3 : 0.125 = 1/8   b, M, 3, d = 4    5       =  4/32    * 4 = 16/32
// +---+---5---+---5---+---+  4 : 0.125 = 1/8   M, c, d, 4 = 4    M       =  4/32    * 1 =  4/32
// |   |   |   |   |   |   |  5 : 0.5   = 4/8   5, 5, 5, 5 = 4                       -----------
// +---b---+---M---+---c---+                                                         SUM = 32/32
// |   |   |   |   |   |   |  a : 1+2
// +---+---5---+---5---+---+  b : 1+3
// |   |   |   |   |   |   |  c : 2+4
// +---3---+---d---+---4---+  d : 3+4
// |   |   |   |   |   |   |  M : 1+2+3+4
// +---+---+---+---+---+---+

// Sample locations:              Sampled by 012,567,10,11,12    Sampled by 3489                Sample weights
//
//    -2  -1   0   1   2             -2  -1   0   1   2             -2  -1   0   1   2             -2  -1   0   1   2
// +---+---+---+---+---+---+      +---+---+---+---+---+---+      +---+---+---+---+---+---+      +---+---+---+---+---+---+
// |   |   |   |   |   |   |      |   |   |   |   |   |   |      |   |   |   |   |   |   |      |   |   |   |   |   |   |
// +---0---+---1---+---2---+ -2   +---0---+---1---+---2---+ -2   +---0---+---1---+---2---+ -2   +---1---+---2---+---1---+ -2
// |   |   |   |   |   |   |      |   |   |   |   |   |   |      |   |   |   |   |   |   |      |   |   |   |   |   |   |
// +---+---3---+---4---+---+ -1   +---+---3---+---4---+---+ -1   +---+---3---+---4---+---+ -1   +---+---4---+---4---+---+ -1
// |   |   |   |   |   |   |      |   |   |   |   |   |   |      |   |   |   |   |   |   |      |   |   |   |   |   |   |
// +---5---+---6---+---7---+  0   +---5---+---6---+---7---+  0   +---5---+---6---+---7---+  0   +---2---+---4---+---2---+  0
// |   |   |   |   |   |   |      |   |   |   |   |   |   |      |   |   |   |   |   |   |      |   |   |   |   |   |   |
// +---+---8---+---9---+---+  1   +---+---8---+---9---+---+  1   +---+---8---+---9---+---+  1   +---+---4---+---4---+---+  1
// |   |   |   |   |   |   |      |   |   |   |   |   |   |      |   |   |   |   |   |   |      |   |   |   |   |   |   |
// +--10---+--11---+--12---+  2   +--10---+--11---+--12---+  2   +--10---+--11---+--12---+  2   +---1---+---2---+---1---+  2
// |   |   |   |   |   |   |      |   |   |   |   |   |   |      |   |   |   |   |   |   |      |   |   |   |   |   |   |
// +---+---+---+---+---+---+      +---+---+---+---+---+---+      +---+---+---+---+---+---+      +---+---+---+---+---+---+

// UPSAMPLING - OUR SOLUTION
//
// - Progressive upsample (and sum the chain as you upscale) as found in [Mittring2012]
// - We filter during upsample (on the flight, as in the downsample case):
//      - l4' = l4
//      - l3' = l3 + blur(l4')
//      - l2' = l2 + blur(l3')
//      - l1' = l1 + blur(l2')
//      - l0' = l0 + blur(l1')   1  [ 1 2 1 ]
// - We use a 3x3 tent filter  ---- [ 2 4 2 ]
//                              16  [ 1 2 1 ]
// - Scaled by a radius parameter
//      - The filter do not map to pixels, has "holes" in it
// - Repeated convolutions converge to a Gaussian [Kraus2007]
// - Simple and fast
//
// +---+---+---+  Sample weights
// | 1 | 2 | 3 |  1,3,7,9  =  1/16 * 4  =  4/16
// +---+---+---+  2,4,6,8  =  2/16 * 4  =  8/16
// | 4 | 5 | 6 |  5        =  4/16 * 4  =  4/16
// +---+---+---+
// | 7 | 8 | 9 |
// +---+---+---+

//  u3 = d3 + blur(d4)
//  u2 = d2 + blur(u3)
//  u1 = d1 + blur(u2)
//  u0 = d0 + blur(u1)

//  u0 = d0 + blur(d1 + blur(d2 + blur(d3 + blur(d4))))
