#include "erhe_scene_renderer/content_wide_line_renderer.hpp"
#include "erhe_scene_renderer/content_wide_line_interface.hpp"
#include "erhe_scene_renderer/content_wide_line_view_writer.hpp"
#include "erhe_scene_renderer/scene_renderer_log.hpp"

#include "erhe_graphics/buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/ring_buffer_client.hpp"
#include "erhe_graphics/ring_buffer_range.hpp"
#include "erhe_graphics/scoped_debug_group.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/state/vertex_input_state.hpp"
#include "erhe_primitive/indexed_edge_lines.hpp"
#include "erhe_verify/verify.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace erhe::scene_renderer {

namespace {

// Bytes per edge-line endpoint: struct edge_line_vertex { vec4 position; vec4 normal; }.
constexpr std::size_t c_edge_line_vertex_byte_count = 8 * sizeof(float);

// The shader variant and bind group layout a draw entry takes.
enum class Line_variant : unsigned int
{
    none = 0,
    plain,
    skinned,
    wind,
    wind_stream,
    indexed
};

// Vertex-pulling backend: content_line_ribbon.vert expands every edge into
// a 6-vertex quad from the mesh's edge-line vertex buffer, so a frame writes
// one view block per record and nothing per edge (doc/erhe/scene_renderer.md).
class Content_wide_line_ribbon_renderer final : public Content_wide_line_renderer
{
public:
    Content_wide_line_ribbon_renderer(
        erhe::graphics::Device&              graphics_device,
        Content_wide_line_interface&         interface_,
        const Content_wide_line_shader_set&  shaders
    );

    void render(
        erhe::graphics::Render_command_encoder& render_encoder,
        const erhe::graphics::Render_pass&      render_pass,
        erhe::graphics::Base_render_pipeline&   pipeline_state,
        erhe::graphics::Color_blend_state*      color_blend_state,
        uint32_t                                group,
        bool                                    multiview
    ) override;

protected:
    void add_record(const Content_wide_line_record& record) override;
    void release_backend_state() override;

private:
    class Draw_entry
    {
    public:
        erhe::graphics::Buffer*           edge_buffer             {nullptr};
        std::size_t                       edge_buffer_byte_offset {0};
        std::size_t                       edge_count              {0};
        glm::mat4                         world_from_node         {1.0f};
        glm::vec4                         color                   {1.0f};
        float                             line_width              {1.0f};
        float                             depth_pull              {0.0f};
        uint32_t                          group                   {0};
        Line_variant                      variant                 {Line_variant::plain};
        erhe::graphics::Buffer*           joint_buffer            {nullptr};
        std::size_t                       joint_buffer_byte_offset{0};
        std::size_t                       joint_buffer_byte_size  {0};
        uint32_t                          base_joint_index        {0};
        glm::vec4                         wind_response           {0.0f};
        glm::vec4                         wind_branch             {0.0f};
        erhe::graphics::Buffer*           wind_buffer             {nullptr};
        uint32_t                          wind_base_word          {0};
        uint32_t                          wind_stride_words       {0};
        erhe::graphics::Buffer*           position_buffer         {nullptr};
        uint32_t                          first_edge              {0};
        uint32_t                          position_base_word      {0};
        uint32_t                          position_stride_words   {0};
        // Written by the first render() that draws the entry, held until end_frame().
        erhe::graphics::Ring_buffer_range view_buffer_range       {};
        bool                              view_written            {false};
    };

    void write_view(Draw_entry& entry);
    void write_wind();
    [[nodiscard]] auto get_stages(Line_variant variant, bool multiview) const -> erhe::graphics::Shader_stages*;
    [[nodiscard]] auto get_layout(Line_variant variant) const -> erhe::graphics::Bind_group_layout*;

    Content_wide_line_shader_set       m_shaders;
    // Empty but non-null: OpenGL core profile draws nothing with VAO 0 bound.
    erhe::graphics::Vertex_input_state m_empty_vertex_input;
    // By Render_pipeline_create_info::get_hash(): the caller's state with this renderer's stages, layout and topology.
    class Kept_pipeline
    {
    public:
        erhe::graphics::Color_blend_state                color_blend; // the pipeline points at it as long as it lives
        std::unique_ptr<erhe::graphics::Render_pipeline> pipeline;
    };
    std::unordered_map<uint64_t, Kept_pipeline> m_pipelines;
    std::vector<Draw_entry>            m_entries;
    // The frame's wind block, written by the first render() that draws a wind entry, held until end_frame().
    erhe::graphics::Ring_buffer_client m_wind_buffer;
    erhe::graphics::Ring_buffer_range  m_wind_buffer_range{};
    bool                               m_wind_written{false};
    bool                               m_indexed_skip_logged{false}; // the first skipped indexed record logs, once
};

Content_wide_line_ribbon_renderer::Content_wide_line_ribbon_renderer(
    erhe::graphics::Device&             graphics_device,
    Content_wide_line_interface&        interface_,
    const Content_wide_line_shader_set& shaders
)
    : Content_wide_line_renderer{graphics_device, interface_}
    , m_shaders                 {shaders}
    , m_empty_vertex_input      {graphics_device, erhe::graphics::Vertex_input_state_data{}}
    , m_wind_buffer{
        graphics_device,
        erhe::graphics::Buffer_target::uniform,
        "Content_wide_line_ribbon_renderer::m_wind_buffer",
        interface_.wind_block.get_binding_point()
    }
{
    ERHE_VERIFY((m_shaders.single_view != nullptr) && m_shaders.single_view->is_valid());
}

void Content_wide_line_ribbon_renderer::add_record(const Content_wide_line_record& record)
{
    // A skinned mesh without per-endpoint joint data, or without the skinned
    // shaders, draws its bind pose; a swaying mesh without edge-line wind
    // data sways at level 0 alone (render() falls back on missing shaders).
    // Indexed edge lines take their own variant, at rest: skinning and wind do not combine with it.
    const bool indexed = (record.position_buffer != nullptr);
    const bool skinned =
        !indexed &&
        record.mesh_is_skinned &&
        (record.joint_buffer != nullptr) &&
        (m_shaders.single_view_skinned != nullptr) &&
        (m_interface.skinned_bind_group_layout != nullptr);
    const bool has_wind   = !indexed && !skinned && (record.vertex_motion == Vertex_motion::wind);
    const bool has_stream = has_wind && (record.wind_buffer != nullptr);
    const Line_variant variant =
        indexed    ? Line_variant::indexed     :
        skinned    ? Line_variant::skinned     :
        has_stream ? Line_variant::wind_stream :
        has_wind   ? Line_variant::wind        :
                     Line_variant::plain;

    // The wind words are read from the pool buffer's start: an endpoint's byte offset need not meet the storage
    // buffer offset alignment.
    ERHE_VERIFY(!has_stream || (((record.wind_buffer_byte_offset % 4) == 0) && ((record.wind_element_size % 4) == 0)));
    // Likewise the edge list and the positions bind from their pool buffers' start.
    ERHE_VERIFY(!indexed || ((record.edge_buffer_byte_offset % erhe::primitive::indexed_edge_byte_size) == 0));
    ERHE_VERIFY(!indexed || (((record.position_byte_offset % 4) == 0) && ((record.position_stride % 4) == 0)));

    m_entries.push_back(Draw_entry{
        .edge_buffer              = record.edge_buffer,
        .edge_buffer_byte_offset  = record.edge_buffer_byte_offset,
        .edge_count               = record.edge_count,
        .world_from_node          = record.world_from_node,
        .color                    = record.color,
        .line_width               = record.line_width,
        .depth_pull               = record.depth_pull,
        .group                    = record.group,
        .variant                  = variant,
        .joint_buffer             = skinned ? record.joint_buffer : nullptr,
        .joint_buffer_byte_offset = skinned ? record.joint_buffer_byte_offset : 0u,
        .joint_buffer_byte_size   = skinned ? record.joint_buffer_byte_size : 0u,
        .base_joint_index         = skinned ? record.base_joint_index : 0u,
        .wind_response            = has_wind ? record.wind_response : glm::vec4{0.0f},
        .wind_branch              = has_wind ? record.wind_branch : glm::vec4{0.0f},
        .wind_buffer              = has_stream ? record.wind_buffer : nullptr,
        .wind_base_word           = has_stream ? static_cast<uint32_t>(record.wind_buffer_byte_offset / 4) : 0u,
        .wind_stride_words        = has_stream ? static_cast<uint32_t>(record.wind_element_size / 4) : 0u,
        .position_buffer          = indexed ? record.position_buffer : nullptr,
        .first_edge               = indexed ? static_cast<uint32_t>(record.edge_buffer_byte_offset / erhe::primitive::indexed_edge_byte_size) : 0u,
        .position_base_word       = indexed ? static_cast<uint32_t>(record.position_byte_offset / 4) : 0u,
        .position_stride_words    = indexed ? static_cast<uint32_t>(record.position_stride / 4) : 0u
    });
}

void Content_wide_line_ribbon_renderer::write_view(Draw_entry& entry)
{
    const std::size_t view_size = m_interface.view_block.get_size_bytes();
    entry.view_buffer_range = m_view_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, view_size);
    write_view_block(
        entry.view_buffer_range.get_span(),
        m_interface.offsets,
        get_frame_params(),
        entry.world_from_node,
        entry.color,
        entry.line_width,
        entry.depth_pull,
        static_cast<uint32_t>(entry.edge_count),
        entry.base_joint_index,
        // The edge-line stream is never quantized (doc/erhe/vertex_position_quantization.md 4.3).
        Position_quantization{},
        Content_wide_line_view_wind{
            .base_word     = entry.wind_base_word,
            .stride_words  = entry.wind_stride_words,
            .wind_response = entry.wind_response,
            .wind_branch   = entry.wind_branch
        },
        Content_wide_line_view_indexed{
            .first_edge            = entry.first_edge,
            .position_base_word    = entry.position_base_word,
            .position_stride_words = entry.position_stride_words
        }
    );
    entry.view_buffer_range.bytes_written(view_size);
    entry.view_buffer_range.close();
    entry.view_written = true;
}

void Content_wide_line_ribbon_renderer::write_wind()
{
    using erhe::graphics::as_span;
    using erhe::graphics::write;

    const std::size_t wind_size = m_interface.wind_block.get_size_bytes();
    m_wind_buffer_range = m_wind_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, wind_size);
    const std::span<std::byte>            data    = m_wind_buffer_range.get_span();
    const Content_wide_line_wind_offsets& offsets = m_interface.wind_offsets;
    const Wind_parameters&                wind    = get_wind_parameters();
    write(data, offsets.wind,      as_span(wind.wind     ));
    write(data, offsets.wind_time, as_span(wind.wind_time));
    for (std::size_t level = 0; level < c_wind_branch_level_count; ++level) {
        write(data, offsets.wind_frequency_ratios + (level * sizeof(glm::vec4)), as_span(wind.wind_frequency_ratios[level]));
        write(data, offsets.wind_amplitudes       + (level * sizeof(glm::vec4)), as_span(wind.wind_amplitudes[level]));
    }
    for (std::size_t wave = 0; wave < c_wind_gust_wave_count; ++wave) {
        write(data, offsets.wind_gust_waves + (wave * sizeof(glm::vec4)), as_span(wind.wind_gust_waves[wave]));
    }
    for (std::size_t wave = 0; wave < c_wind_leaf_wave_count; ++wave) {
        write(data, offsets.wind_leaf_waves + (wave * sizeof(glm::vec4)), as_span(wind.wind_leaf_waves[wave]));
    }
    write(data, offsets.wind_leaf_amplitudes, as_span(wind.wind_leaf_amplitudes));
    m_wind_buffer_range.bytes_written(wind_size);
    m_wind_buffer_range.close();
    m_wind_written = true;
}

auto Content_wide_line_ribbon_renderer::get_stages(const Line_variant variant, const bool multiview) const -> erhe::graphics::Shader_stages*
{
    switch (variant) {
        case Line_variant::plain:       return multiview ? m_shaders.multiview             : m_shaders.single_view;
        case Line_variant::skinned:     return multiview ? m_shaders.multiview_skinned     : m_shaders.single_view_skinned;
        case Line_variant::wind:        return multiview ? m_shaders.multiview_wind        : m_shaders.single_view_wind;
        case Line_variant::wind_stream: return multiview ? m_shaders.multiview_wind_stream : m_shaders.single_view_wind_stream;
        case Line_variant::indexed:     return multiview ? m_shaders.multiview_indexed     : m_shaders.single_view_indexed;
        default:                        return nullptr;
    }
}

auto Content_wide_line_ribbon_renderer::get_layout(const Line_variant variant) const -> erhe::graphics::Bind_group_layout*
{
    switch (variant) {
        case Line_variant::plain:       return m_interface.bind_group_layout.get();
        case Line_variant::skinned:     return m_interface.skinned_bind_group_layout.get();
        case Line_variant::wind:        return m_interface.wind_bind_group_layout.get();
        case Line_variant::wind_stream: return m_interface.wind_stream_bind_group_layout.get();
        case Line_variant::indexed:     return m_interface.indexed_bind_group_layout.get();
        default:                        return nullptr;
    }
}

void Content_wide_line_ribbon_renderer::render(
    erhe::graphics::Render_command_encoder& render_encoder,
    const erhe::graphics::Render_pass&      render_pass,
    erhe::graphics::Base_render_pipeline&   pipeline_state,
    erhe::graphics::Color_blend_state*      color_blend_state,
    const uint32_t                          group,
    const bool                              multiview
)
{
    if (m_entries.empty()) {
        return;
    }

    erhe::graphics::Scoped_debug_group debug_scope{
        render_encoder.get_command_buffer(),
        "Content_wide_line_ribbon_renderer::render"
    };

    erhe::graphics::Ring_buffer_client* joint_buffer_client = get_joint_buffer_client();
    erhe::graphics::Ring_buffer_range&  joint_buffer_range  = get_joint_buffer_range();

    erhe::graphics::Render_pipeline_create_info create_info{.base = pipeline_state.data};
    // The caller's state was built for line topology.
    create_info.base.input_assembly = erhe::graphics::Input_assembly_state::triangle;
    // Back-face culling stays off: the ribbon's screen-space winding says
    // nothing about the surface's facing.
    create_info.base.rasterization.face_cull_enable = false;
    create_info.base.color_blend                    = color_blend_state;
    create_info.base.color_blend_attachments        = {};
    create_info.vertex_input                        = &m_empty_vertex_input;
    create_info.set_format_from_render_pass(render_pass.get_descriptor());

    const auto get_pipeline = [&](const Line_variant variant) -> const erhe::graphics::Render_pipeline* {
        create_info.base.bind_group_layout = get_layout(variant);
        create_info.shader_stages          = get_stages(variant, multiview);
        Kept_pipeline& kept = m_pipelines[create_info.get_hash()];
        if (!kept.pipeline) {
            erhe::graphics::Render_pipeline_create_info kept_create_info{create_info};
            if (color_blend_state != nullptr) {
                kept.color_blend                  = *color_blend_state;
                kept_create_info.base.color_blend = &kept.color_blend;
            }
            kept.pipeline = std::make_unique<erhe::graphics::Render_pipeline>(m_graphics_device, kept_create_info);
        }
        return kept.pipeline->is_valid() ? kept.pipeline.get() : nullptr;
    };

    // A variant whose shaders are missing or invalid draws the entry at rest (bind pose for a skinned mesh).
    const auto is_drawable = [&](const Line_variant variant) -> bool {
        erhe::graphics::Shader_stages* const stages = get_stages(variant, multiview);
        if ((stages == nullptr) || !stages->is_valid() || (get_layout(variant) == nullptr)) {
            return false;
        }
        return (variant != Line_variant::skinned) || (joint_buffer_client != nullptr);
    };

    // A layout switch invalidates the bound descriptors, so the joint and
    // wind blocks are rebound on each switch.
    Line_variant bound_variant = Line_variant::none;
    for (Draw_entry& entry : m_entries) {
        if ((entry.group != group) || (entry.edge_count == 0)) {
            continue;
        }
        Line_variant variant = entry.variant;
        // Indexed edges have no endpoint pairs to fall back on.
        if ((variant == Line_variant::indexed) && !is_drawable(variant)) {
            if (!m_indexed_skip_logged) {
                log_render->error("Content wide line renderer: no valid indexed shader variant ({}), indexed edge lines do not draw", multiview ? "multiview" : "single view");
                m_indexed_skip_logged = true;
            }
            continue;
        }
        if ((variant == Line_variant::wind_stream) && !is_drawable(variant)) {
            variant = Line_variant::wind;
        }
        if (!is_drawable(variant)) {
            variant = Line_variant::plain;
        }
        if (!is_drawable(variant)) {
            continue;
        }
        if (variant != bound_variant) {
            const erhe::graphics::Render_pipeline* const pipeline = get_pipeline(variant);
            if (pipeline == nullptr) {
                continue;
            }
            render_encoder.set_bind_group_layout(get_layout(variant));
            render_encoder.set_render_pipeline(*pipeline);
            if (variant == Line_variant::skinned) {
                joint_buffer_client->bind(render_encoder, joint_buffer_range);
            }
            if ((variant == Line_variant::wind) || (variant == Line_variant::wind_stream)) {
                if (!m_wind_written) {
                    write_wind();
                }
                m_wind_buffer.bind(render_encoder, m_wind_buffer_range);
            }
            bound_variant = variant;
        }
        if (!entry.view_written) {
            write_view(entry);
        }
        if (variant == Line_variant::indexed) {
            render_encoder.set_buffer(
                erhe::graphics::Buffer_target::storage,
                entry.edge_buffer,
                0,
                entry.edge_buffer->get_capacity_byte_count(),
                m_interface.indexed_edge_buffer_block->get_binding_point()
            );
            render_encoder.set_buffer(
                erhe::graphics::Buffer_target::storage,
                entry.position_buffer,
                0,
                entry.position_buffer->get_capacity_byte_count(),
                m_interface.edge_line_position_buffer_block->get_binding_point()
            );
        } else {
            render_encoder.set_buffer(
                erhe::graphics::Buffer_target::storage,
                entry.edge_buffer,
                entry.edge_buffer_byte_offset,
                entry.edge_count * 2 * c_edge_line_vertex_byte_count,
                m_interface.edge_line_vertex_buffer_block->get_binding_point()
            );
        }
        if (variant == Line_variant::skinned) {
            render_encoder.set_buffer(
                erhe::graphics::Buffer_target::storage,
                entry.joint_buffer,
                entry.joint_buffer_byte_offset,
                entry.joint_buffer_byte_size,
                m_interface.edge_line_joint_vertex_buffer_block->get_binding_point()
            );
        }
        if (variant == Line_variant::wind_stream) {
            render_encoder.set_buffer(
                erhe::graphics::Buffer_target::storage,
                entry.wind_buffer,
                0,
                entry.wind_buffer->get_capacity_byte_count(),
                m_interface.edge_line_wind_buffer_block->get_binding_point()
            );
        }
        m_view_buffer.bind(render_encoder, entry.view_buffer_range);
        render_encoder.draw_primitives(
            erhe::graphics::Primitive_type::triangle,
            0,
            static_cast<uint32_t>(6 * entry.edge_count)
        );
    }
}

void Content_wide_line_ribbon_renderer::release_backend_state()
{
    for (Draw_entry& entry : m_entries) {
        if (entry.view_written) {
            entry.view_buffer_range.release();
        }
    }
    m_entries.clear();
    if (m_wind_written) {
        m_wind_buffer_range.release();
        m_wind_buffer_range = erhe::graphics::Ring_buffer_range{};
        m_wind_written      = false;
    }
}

} // anonymous namespace

auto make_content_wide_line_renderer(
    erhe::graphics::Device&             graphics_device,
    Content_wide_line_interface&        interface_,
    const Content_wide_line_shader_set& shaders
) -> std::unique_ptr<Content_wide_line_renderer>
{
    if ((shaders.single_view == nullptr) || !shaders.single_view->is_valid()) {
        return nullptr;
    }
    return std::make_unique<Content_wide_line_ribbon_renderer>(graphics_device, interface_, shaders);
}

} // namespace erhe::scene_renderer
