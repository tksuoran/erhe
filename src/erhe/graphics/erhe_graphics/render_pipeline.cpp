#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/surface.hpp"
#include "erhe_graphics/swapchain.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_graphics/state/vertex_input_state.hpp"
#include "erhe_hash/hash.hpp"
#include "erhe_verify/verify.hpp"

#if defined(ERHE_GRAPHICS_API_OPENGL)
#   include "erhe_graphics/gl/gl_render_pipeline.hpp"
#elif defined(ERHE_GRAPHICS_API_VULKAN)
#   include "erhe_graphics/vulkan/vulkan_render_pipeline.hpp"
#elif defined(ERHE_GRAPHICS_API_METAL4)
#   include "erhe_graphics/metal4/metal4_render_pipeline.hpp"
#elif defined(ERHE_GRAPHICS_API_METAL)
#   include "erhe_graphics/metal/metal_render_pipeline.hpp"
#elif defined(ERHE_GRAPHICS_API_NONE)
#   include "erhe_graphics/null/null_render_pipeline.hpp"
#endif

namespace erhe::graphics {

void Render_pipeline_create_info::set_format_from_render_pass(const Render_pass_descriptor& desc)
{
    color_attachment_count = 0;
    color_attachment_formats.fill(erhe::dataformat::Format::format_undefined);
    depth_attachment_format   = erhe::dataformat::Format::format_undefined;
    stencil_attachment_format = erhe::dataformat::Format::format_undefined;
    sample_count = 1;
    view_mask    = desc.view_mask;
    // FDM presence participates in render-pass compatibility on Vulkan
    // (VK_EXT_fragment_density_map). Identical for swapchain and off-screen
    // descriptors -- the actual texture is set on Render_pass_descriptor
    // regardless of swapchain/offscreen, so derive once up front.
    fragment_density_map = (desc.fragment_density_map_texture != nullptr);

    // Swapchain render passes: color/depth formats come from the swapchain, not textures
    if (desc.swapchain != nullptr) {
        color_attachment_formats[0] = desc.swapchain->get_color_format();
        color_attachment_count = 1;
        erhe::dataformat::Format depth_fmt = desc.swapchain->get_depth_format();
        if (depth_fmt != erhe::dataformat::Format::format_undefined) {
            depth_attachment_format = depth_fmt;
        }
        // Swapchain depth may also come from an explicit depth attachment texture
        if (desc.depth_attachment.is_defined() && (desc.depth_attachment.texture != nullptr)) {
            depth_attachment_format = desc.depth_attachment.texture->get_pixelformat();
        }
        // Stencil format must be picked up too -- Metal validates that the
        // pipeline's stencil pixel format matches the framebuffer's, and a
        // swapchain pass that uses a depth+stencil format texture (e.g.
        // d32_sfloat_s8_uint) will fail validation if the pipeline has
        // stencil_attachment_format == undefined.
        if (desc.stencil_attachment.is_defined() && (desc.stencil_attachment.texture != nullptr)) {
            stencil_attachment_format = desc.stencil_attachment.texture->get_pixelformat();
        }
        return;
    }

#if defined(ERHE_GRAPHICS_API_VULKAN)
    // Headless (surfaceless) emulated swapchain: there is no public Swapchain,
    // so the backbuffer color/depth formats come from the Surface instead.
    // Mirrors the swapchain branch above so the pipeline's compatibility render
    // pass matches the emulated swapchain render pass (VUID-vkCmdDraw-renderPass-02684).
    if (desc.surface != nullptr) {
        const erhe::dataformat::Format color_fmt = desc.surface->get_color_format();
        if (color_fmt != erhe::dataformat::Format::format_undefined) {
            color_attachment_formats[0] = color_fmt;
            color_attachment_count = 1;
            const erhe::dataformat::Format depth_fmt = desc.surface->get_depth_format();
            if (depth_fmt != erhe::dataformat::Format::format_undefined) {
                depth_attachment_format = depth_fmt;
            }
            return;
        }
    }
#endif

    // Off-screen render passes: formats come from attachment textures
    for (std::size_t i = 0; i < desc.color_attachments.size(); ++i) {
        const Render_pass_attachment_descriptor& att = desc.color_attachments[i];
        if (att.is_defined() && (att.texture != nullptr)) {
            color_attachment_formats[color_attachment_count] = att.texture->get_pixelformat();
            ++color_attachment_count;
        }
    }

    if (desc.depth_attachment.is_defined() && (desc.depth_attachment.texture != nullptr)) {
        depth_attachment_format = desc.depth_attachment.texture->get_pixelformat();
        const int tex_sample_count = desc.depth_attachment.texture->get_sample_count();
        if (tex_sample_count > 0) {
            sample_count = static_cast<unsigned int>(tex_sample_count);
        }
    }
    if (desc.stencil_attachment.is_defined() && (desc.stencil_attachment.texture != nullptr)) {
        stencil_attachment_format = desc.stencil_attachment.texture->get_pixelformat();
    }

    // Get sample count from color attachments if not set from depth
    if (sample_count == 1) {
        for (std::size_t i = 0; i < desc.color_attachments.size(); ++i) {
            const Render_pass_attachment_descriptor& att = desc.color_attachments[i];
            if (att.is_defined() && (att.texture != nullptr)) {
                const int tex_sample_count = att.texture->get_sample_count();
                if (tex_sample_count > 1) {
                    sample_count = static_cast<unsigned int>(tex_sample_count);
                    break;
                }
            }
        }
    }
}

// --- Render_pipeline ---

Render_pipeline::Render_pipeline(Device& device, const Render_pipeline_create_info& create_info)
    : m_create_info{create_info}
    , m_impl       {std::make_unique<Render_pipeline_impl>(device, create_info)}
{
}

Render_pipeline::~Render_pipeline() noexcept = default;

Render_pipeline::Render_pipeline(Render_pipeline&& other) noexcept = default;

auto Render_pipeline::operator=(Render_pipeline&& other) noexcept -> Render_pipeline& = default;

auto Render_pipeline::get_impl() -> Render_pipeline_impl&
{
    return *m_impl;
}

auto Render_pipeline::get_impl() const -> const Render_pipeline_impl&
{
    return *m_impl;
}

auto Render_pipeline::get_debug_label() const -> erhe::utility::Debug_label
{
    return m_create_info.base.debug_label;
}

auto Render_pipeline::is_valid() const -> bool
{
    return (m_impl != nullptr) && m_impl->is_valid();
}

auto Render_pipeline::get_create_info() const -> const Render_pipeline_create_info&
{
    return m_create_info;
}

auto Base_render_pipeline_create_info::get_color_blend(const std::size_t color_attachment) const -> const Color_blend_state&
{
    if ((color_attachment < color_blend_attachments.size()) && (color_blend_attachments[color_attachment] != nullptr)) {
        return *color_blend_attachments[color_attachment];
    }
    return (color_blend != nullptr) ? *color_blend : Color_blend_state::color_blend_disabled;
}

auto Base_render_pipeline_create_info::has_color_blend_attachments() const -> bool
{
    for (const Color_blend_state* state : color_blend_attachments) {
        if (state != nullptr) {
            return true;
        }
    }
    return false;
}

// --- Base_render_pipeline ---

Base_render_pipeline::Base_render_pipeline() = default;

Base_render_pipeline::Base_render_pipeline(Device& device, const Base_render_pipeline_create_info& create_info)
    : data    {std::move(create_info)}
    , m_device{&device}
{
}

Base_render_pipeline::~Base_render_pipeline() noexcept = default;

Base_render_pipeline::Base_render_pipeline(Base_render_pipeline&& other) noexcept
    : data      {std::move(other.data)}
    , m_device  {other.m_device}
    , m_variants{std::move(other.m_variants)}
{
    other.m_device = nullptr;
}

auto Base_render_pipeline::operator=(Base_render_pipeline&& other) noexcept -> Base_render_pipeline&
{
    if (this != &other) {
        data       = std::move(other.data);
        m_device   = other.m_device;
        m_variants = std::move(other.m_variants);
        other.m_device = nullptr;
    }
    return *this;
}

[[nodiscard]] auto Render_pipeline_create_info::get_hash() const -> uint64_t
{
    uint64_t 
    v = erhe::hash::hash(&base.input_assembly,       sizeof(Input_assembly_state));
    v = erhe::hash::hash(&base.multisample,          sizeof(Multisample_state), v);
    v = erhe::hash::hash(&base.viewport_depth_range, sizeof(Viewport_depth_range_state), v);
    v = erhe::hash::hash(&base.rasterization,        sizeof(Rasterization_state), v);
    v = erhe::hash::hash(&base.depth_stencil,        sizeof(Depth_stencil_state), v);
    v = erhe::hash::hash(&base.bind_group_layout,    sizeof(Bind_group_layout*), v);
    v = erhe::hash::hash(static_cast<uint8_t>(base.indirect_count_draws), v);
    if (base.color_blend != nullptr) {
        v = erhe::hash::hash(base.color_blend, sizeof(Color_blend_state), v);
    }
    for (std::size_t i = 0; i < base.color_blend_attachments.size(); ++i) {
        if (base.color_blend_attachments[i] != nullptr) {
            v = erhe::hash::hash(static_cast<uint8_t>(i + 1), v);
            v = erhe::hash::hash(base.color_blend_attachments[i], sizeof(Color_blend_state), v);
        }
    }
    if (shader_stages != nullptr) {
        // Pointer
        v = erhe::hash::hash(&shader_stages, sizeof(Shader_stages*), v);
    }
    if (vertex_input != nullptr) {
        v = erhe::hash::hash(&vertex_input->get_data(), sizeof(Vertex_input_state_data), v);
    }
    if (vertex_format != nullptr) {
        v = erhe::hash::hash(vertex_format->get_hash(), v);
    }
    v = erhe::hash::hash(static_cast<uint8_t>(color_attachment_count), v);
    for (unsigned i = 0; i < color_attachment_count; ++i) {
        v = erhe::hash::hash(static_cast<uint8_t>(color_attachment_formats[i]), v);
    }
    v = erhe::hash::hash(static_cast<uint8_t>(depth_attachment_format), v);
    v = erhe::hash::hash(static_cast<uint8_t>(stencil_attachment_format), v);
    v = erhe::hash::hash(static_cast<uint8_t>(sample_count), v);
    v = erhe::hash::hash(static_cast<uint8_t>(view_mask), v);
    // FDM presence: VK_EXT_fragment_density_map renderpass compatibility
    // requires the pipeline's compat-RP to have an FDM attachment iff the
    // in-use RP does. Different pipeline variants for FDM vs non-FDM
    // contexts -- include the bool in the variant cache key.
    v = erhe::hash::hash(static_cast<uint8_t>(fragment_density_map ? 1u : 0u), v);

    return v;
}

auto Base_render_pipeline::get_pipeline_for(
    const Render_pass_descriptor&          render_pass_desc,
    const Color_blend_state*               color_blend,
    const Shader_stages*                   shader_stages,
    const Vertex_input_state*              vertex_input,
    const erhe::dataformat::Vertex_format* vertex_format,
    const bool                             front_face_flip,
    const bool                             disable_face_culling,
    const Indirect_count_draw_support      indirect_count_draws,
    const Color_blend_attachments* const   color_blend_attachments
) -> Render_pipeline*
{
    if (m_device == nullptr) {
        return nullptr;
    }

    // Build a create info with format info from the render pass
    Render_pipeline_create_info ci{
        .base          = data,
        .shader_stages = shader_stages,
        .vertex_input  = vertex_input,
        .vertex_format = vertex_format
    };

    if (data.color_blend == nullptr) {
        ci.base.color_blend = color_blend;
    }
    if (color_blend_attachments != nullptr) {
        ci.base.color_blend_attachments = *color_blend_attachments;
    }

    if (front_face_flip) {
        ci.base.rasterization = ci.base.rasterization.with_winding_flip();
    }

    if (disable_face_culling) {
        ci.base.rasterization = ci.base.rasterization.with_face_culling_disabled();
    }

    if (indirect_count_draws == Indirect_count_draw_support::enabled) {
        ci.base.indirect_count_draws = Indirect_count_draw_support::enabled;
    }

    ci.set_format_from_render_pass(render_pass_desc);

    const uint64_t hash = ci.get_hash();

    {
        std::lock_guard<std::mutex> lock{m_mutex};
        auto it = m_variants.find(hash);
        if (it != m_variants.end()) {
            return it->second.get();
        }
    }

    // Create new variant
    auto pipeline = std::make_unique<Render_pipeline>(*m_device, ci);
    if (!pipeline->is_valid()) {
        return nullptr;
    }

    std::lock_guard<std::mutex> lock{m_mutex};
    auto [it, inserted] = m_variants.emplace(hash, std::move(pipeline));
    return it->second.get();
}

auto Base_render_pipeline::get_create_info() const -> const Base_render_pipeline_create_info&
{
    return data;
}

} // namespace erhe::graphics
