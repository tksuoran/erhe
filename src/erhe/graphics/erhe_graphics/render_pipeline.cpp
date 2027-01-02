#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/shader_stages.hpp"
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

#include <type_traits>

namespace erhe::graphics {

auto make_render_pass_format(const Render_pass_descriptor& desc) -> Render_pass_format
{
    Render_pass_format format;
    format.color_attachment_formats.fill(erhe::dataformat::Format::format_undefined);
    format.view_mask = desc.view_mask;
    // FDM presence participates in render-pass compatibility on Vulkan
    // (VK_EXT_fragment_density_map). Identical for swapchain and off-screen
    // descriptors -- the actual texture is set on Render_pass_descriptor
    // regardless of swapchain/offscreen, so derive once up front.
    format.fragment_density_map = (desc.fragment_density_map_texture != nullptr);

    // Swapchain render passes: color/depth formats come from the swapchain, not textures
    if (desc.swapchain != nullptr) {
        format.color_attachment_formats[0] = desc.swapchain->get_color_format();
        format.color_attachment_count = 1;
        erhe::dataformat::Format depth_fmt = desc.swapchain->get_depth_format();
        if (depth_fmt != erhe::dataformat::Format::format_undefined) {
            format.depth_attachment_format = depth_fmt;
        }
        // Swapchain depth may also come from an explicit depth attachment texture
        if (desc.depth_attachment.is_defined() && (desc.depth_attachment.texture != nullptr)) {
            format.depth_attachment_format = desc.depth_attachment.texture->get_pixelformat();
        }
        // Stencil format must be picked up too -- Metal validates that the
        // pipeline's stencil pixel format matches the framebuffer's, and a
        // swapchain pass that uses a depth+stencil format texture (e.g.
        // d32_sfloat_s8_uint) will fail validation if the pipeline has
        // stencil_attachment_format == undefined.
        if (desc.stencil_attachment.is_defined() && (desc.stencil_attachment.texture != nullptr)) {
            format.stencil_attachment_format = desc.stencil_attachment.texture->get_pixelformat();
        }
        return format;
    }

#if defined(ERHE_GRAPHICS_API_VULKAN)
    // Headless (surfaceless) emulated swapchain: there is no public Swapchain,
    // so the backbuffer color/depth formats come from the Surface instead.
    // Mirrors the swapchain branch above so the pipeline's compatibility render
    // pass matches the emulated swapchain render pass (VUID-vkCmdDraw-renderPass-02684).
    if (desc.surface != nullptr) {
        const erhe::dataformat::Format color_fmt = desc.surface->get_color_format();
        if (color_fmt != erhe::dataformat::Format::format_undefined) {
            format.color_attachment_formats[0] = color_fmt;
            format.color_attachment_count = 1;
            const erhe::dataformat::Format depth_fmt = desc.surface->get_depth_format();
            if (depth_fmt != erhe::dataformat::Format::format_undefined) {
                format.depth_attachment_format = depth_fmt;
            }
            return format;
        }
    }
#endif

    // Off-screen render passes: formats come from attachment textures
    for (std::size_t i = 0; i < desc.color_attachments.size(); ++i) {
        const Render_pass_attachment_descriptor& att = desc.color_attachments[i];
        if (att.is_defined() && (att.texture != nullptr)) {
            format.color_attachment_formats[format.color_attachment_count] = att.texture->get_pixelformat();
            ++format.color_attachment_count;
        }
    }

    if (desc.depth_attachment.is_defined() && (desc.depth_attachment.texture != nullptr)) {
        format.depth_attachment_format = desc.depth_attachment.texture->get_pixelformat();
        const int tex_sample_count = desc.depth_attachment.texture->get_sample_count();
        if (tex_sample_count > 0) {
            format.sample_count = static_cast<unsigned int>(tex_sample_count);
        }
    }
    if (desc.stencil_attachment.is_defined() && (desc.stencil_attachment.texture != nullptr)) {
        format.stencil_attachment_format = desc.stencil_attachment.texture->get_pixelformat();
    }

    // Get sample count from color attachments if not set from depth
    if (format.sample_count == 1) {
        for (std::size_t i = 0; i < desc.color_attachments.size(); ++i) {
            const Render_pass_attachment_descriptor& att = desc.color_attachments[i];
            if (att.is_defined() && (att.texture != nullptr)) {
                const int tex_sample_count = att.texture->get_sample_count();
                if (tex_sample_count > 1) {
                    format.sample_count = static_cast<unsigned int>(tex_sample_count);
                    break;
                }
            }
        }
    }
    return format;
}

void Render_pipeline_create_info::set_format(const Render_pass_format& format)
{
    color_attachment_count    = format.color_attachment_count;
    color_attachment_formats  = format.color_attachment_formats;
    depth_attachment_format   = format.depth_attachment_format;
    stencil_attachment_format = format.stencil_attachment_format;
    sample_count              = format.sample_count;
    view_mask                 = format.view_mask;
    fragment_density_map      = format.fragment_density_map;
}

void Render_pipeline_create_info::set_format_from_render_pass(const Render_pass_descriptor& desc)
{
    set_format(make_render_pass_format(desc));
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

Base_render_pipeline::~Base_render_pipeline() noexcept
{
    notify_destroyed();
}

Base_render_pipeline::Base_render_pipeline(Base_render_pipeline&& other) noexcept
{
    *this = std::move(other);
}

auto Base_render_pipeline::operator=(Base_render_pipeline&& other) noexcept -> Base_render_pipeline&
{
    if (this != &other) {
        // Observers know a pipeline by address: both addresses lose their variants.
        notify_destroyed();
        other.notify_destroyed();
        data       = std::move(other.data);
        m_device   = other.m_device;
        m_variants = std::move(other.m_variants);
        other.m_device = nullptr;
    }
    return *this;
}

void Base_render_pipeline::notify_destroyed() noexcept
{
    if (m_device != nullptr) {
        m_device->notify_base_render_pipeline_destroyed(*this);
    }
}

namespace {

// The variant key read in place: a lookup copies no Debug_label (heap).
class Pipeline_key
{
public:
    const Base_render_pipeline_create_info& base;
    const Rasterization_state&              rasterization;
    const Color_blend_state*                color_blend;
    const Color_blend_attachments&          color_blend_attachments;
    Indirect_count_draw_support             indirect_count_draws;
    const Shader_stages*                    shader_stages;
    const Vertex_input_state*               vertex_input;
    const erhe::dataformat::Vertex_format*  vertex_format;
    const Render_pass_format&               format;
};

// The states are hashed by member: their padding bytes differ between equal states.
template <typename T>
    requires (std::is_enum_v<T> || std::is_same_v<T, bool>)
[[nodiscard]] auto hash_value(const T value, const uint64_t seed) -> uint64_t
{
    return erhe::hash::hash(static_cast<uint8_t>(value), seed);
}

[[nodiscard]] auto hash_value(const unsigned int value, const uint64_t seed) -> uint64_t
{
    return erhe::hash::hash(&value, sizeof(unsigned int), seed);
}

[[nodiscard]] auto hash_state(const Input_assembly_state& state, uint64_t v) -> uint64_t
{
    v = hash_value(state.primitive_topology, v);
    return hash_value(state.primitive_restart, v);
}

[[nodiscard]] auto hash_state(const Multisample_state& state, uint64_t v) -> uint64_t
{
    v = hash_value(state.sample_shading_enable, v);
    v = hash_value(state.alpha_to_coverage_enable, v);
    v = hash_value(state.alpha_to_one_enable, v);
    return erhe::hash::hash(state.min_sample_shading, v);
}

[[nodiscard]] auto hash_state(const Viewport_depth_range_state& state, uint64_t v) -> uint64_t
{
    v = erhe::hash::hash(state.min_depth, v);
    return erhe::hash::hash(state.max_depth, v);
}

[[nodiscard]] auto hash_state(const Rasterization_state& state, uint64_t v) -> uint64_t
{
    v = hash_value(state.depth_clamp_enable, v);
    v = hash_value(state.face_cull_enable, v);
    v = hash_value(state.cull_face_mode, v);
    v = hash_value(state.front_face_direction, v);
    v = hash_value(state.polygon_mode, v);
    v = hash_value(state.conservative_enable, v);
    return hash_value(state.depth_bias_enable, v);
}

[[nodiscard]] auto hash_state(const Stencil_op_state& state, uint64_t v) -> uint64_t
{
    v = hash_value(state.stencil_fail_op, v);
    v = hash_value(state.z_fail_op, v);
    v = hash_value(state.z_pass_op, v);
    v = hash_value(state.function, v);
    v = hash_value(state.reference, v);
    v = hash_value(state.test_mask, v);
    return hash_value(state.write_mask, v);
}

[[nodiscard]] auto hash_state(const Depth_stencil_state& state, uint64_t v) -> uint64_t
{
    v = hash_value(state.depth_test_enable, v);
    v = hash_value(state.depth_write_enable, v);
    v = hash_value(state.depth_compare_op, v);
    v = hash_value(state.stencil_test_enable, v);
    v = hash_state(state.stencil_front, v);
    return hash_state(state.stencil_back, v);
}

[[nodiscard]] auto hash_state(const Blend_state_component& state, uint64_t v) -> uint64_t
{
    v = hash_value(state.equation_mode, v);
    v = hash_value(state.source_factor, v);
    return hash_value(state.destination_factor, v);
}

[[nodiscard]] auto hash_state(const Color_blend_state& state, uint64_t v) -> uint64_t
{
    v = hash_value(state.enabled, v);
    v = hash_state(state.rgb, v);
    v = hash_state(state.alpha, v);
    for (const float component : state.constant) {
        v = erhe::hash::hash(component, v);
    }
    v = hash_value(state.write_mask.red, v);
    v = hash_value(state.write_mask.green, v);
    v = hash_value(state.write_mask.blue, v);
    return hash_value(state.write_mask.alpha, v);
}

[[nodiscard]] auto hash_pipeline_key(const Pipeline_key& key) -> uint64_t
{
    uint64_t v = hash_state(key.base.input_assembly, erhe::hash::c_seed);
    v = hash_state(key.base.multisample, v);
    v = hash_state(key.base.viewport_depth_range, v);
    v = hash_state(key.rasterization, v);
    v = hash_state(key.base.depth_stencil, v);
    v = erhe::hash::hash(&key.base.bind_group_layout,    sizeof(Bind_group_layout*), v);
    v = erhe::hash::hash(static_cast<uint8_t>(key.indirect_count_draws), v);
    if (key.color_blend != nullptr) {
        v = hash_state(*key.color_blend, v);
    }
    for (std::size_t i = 0; i < key.color_blend_attachments.size(); ++i) {
        if (key.color_blend_attachments[i] != nullptr) {
            v = erhe::hash::hash(static_cast<uint8_t>(i + 1), v);
            v = hash_state(*key.color_blend_attachments[i], v);
        }
    }
    if (key.shader_stages != nullptr) {
        // Pointer
        v = erhe::hash::hash(&key.shader_stages, sizeof(Shader_stages*), v);
        const uint64_t reload_serial = key.shader_stages->get_reload_serial();
        v = erhe::hash::hash(&reload_serial, sizeof(uint64_t), v);
    }
    if (key.vertex_input != nullptr) {
        v = erhe::hash::hash(&key.vertex_input->get_data(), sizeof(Vertex_input_state_data), v);
    }
    if (key.vertex_format != nullptr) {
        v = erhe::hash::hash(key.vertex_format->get_hash(), v);
    }
    const Render_pass_format& format = key.format;
    v = erhe::hash::hash(static_cast<uint8_t>(format.color_attachment_count), v);
    for (unsigned i = 0; i < format.color_attachment_count; ++i) {
        v = erhe::hash::hash(static_cast<uint8_t>(format.color_attachment_formats[i]), v);
    }
    v = erhe::hash::hash(static_cast<uint8_t>(format.depth_attachment_format), v);
    v = erhe::hash::hash(static_cast<uint8_t>(format.stencil_attachment_format), v);
    v = erhe::hash::hash(static_cast<uint8_t>(format.sample_count), v);
    v = erhe::hash::hash(static_cast<uint8_t>(format.view_mask), v);
    // FDM presence: VK_EXT_fragment_density_map renderpass compatibility
    // requires the pipeline's compat-RP to have an FDM attachment iff the
    // in-use RP does. Different pipeline variants for FDM vs non-FDM
    // contexts -- include the bool in the variant cache key.
    v = erhe::hash::hash(static_cast<uint8_t>(format.fragment_density_map ? 1u : 0u), v);

    return v;
}

} // namespace

[[nodiscard]] auto Render_pipeline_create_info::get_hash() const -> uint64_t
{
    const Render_pass_format format{
        .color_attachment_count    = color_attachment_count,
        .color_attachment_formats  = color_attachment_formats,
        .depth_attachment_format   = depth_attachment_format,
        .stencil_attachment_format = stencil_attachment_format,
        .sample_count              = sample_count,
        .view_mask                 = view_mask,
        .fragment_density_map      = fragment_density_map
    };
    return hash_pipeline_key(
        Pipeline_key{
            .base                    = base,
            .rasterization           = base.rasterization,
            .color_blend             = base.color_blend,
            .color_blend_attachments = base.color_blend_attachments,
            .indirect_count_draws    = base.indirect_count_draws,
            .shader_stages           = shader_stages,
            .vertex_input            = vertex_input,
            .vertex_format           = vertex_format,
            .format                  = format
        }
    );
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
    return get_pipeline_for(
        Render_pipeline_variant_arguments{
            .render_pass_desc        = &render_pass_desc,
            .color_blend             = color_blend,
            .shader_stages           = shader_stages,
            .vertex_input            = vertex_input,
            .vertex_format           = vertex_format,
            .front_face_flip         = front_face_flip ? Front_face_flip::enabled : Front_face_flip::disabled,
            .face_culling            = disable_face_culling ? Face_culling::disabled : Face_culling::base,
            .indirect_count_draws    = indirect_count_draws,
            .color_blend_attachments = color_blend_attachments
        }
    );
}

auto Base_render_pipeline::hash_variant_arguments(
    const Render_pipeline_variant_arguments& arguments,
    Render_pipeline_create_info* const       create_info
) const -> uint64_t
{
    ERHE_VERIFY(arguments.render_pass_desc != nullptr);
    const Color_blend_state* const effective_color_blend = (data.color_blend != nullptr) ? data.color_blend : arguments.color_blend;
    const Color_blend_attachments& effective_attachments = (arguments.color_blend_attachments != nullptr) ? *arguments.color_blend_attachments : data.color_blend_attachments;
    Rasterization_state rasterization = data.rasterization;
    if (arguments.front_face_flip == Front_face_flip::enabled) {
        rasterization = rasterization.with_winding_flip();
    }
    if (arguments.face_culling == Face_culling::disabled) {
        rasterization = rasterization.with_face_culling_disabled();
    }
    const Indirect_count_draw_support effective_indirect = (arguments.indirect_count_draws == Indirect_count_draw_support::enabled)
        ? Indirect_count_draw_support::enabled
        : data.indirect_count_draws;
    const Render_pass_format format = make_render_pass_format(*arguments.render_pass_desc);

    if (create_info != nullptr) {
        *create_info = Render_pipeline_create_info{
            .base          = data,
            .shader_stages = arguments.shader_stages,
            .vertex_input  = arguments.vertex_input,
            .vertex_format = arguments.vertex_format
        };
        create_info->base.color_blend             = effective_color_blend;
        create_info->base.color_blend_attachments = effective_attachments;
        create_info->base.rasterization           = rasterization;
        create_info->base.indirect_count_draws    = effective_indirect;
        create_info->set_format(format);
    }
    return hash_pipeline_key(
        Pipeline_key{
            .base                    = data,
            .rasterization           = rasterization,
            .color_blend             = effective_color_blend,
            .color_blend_attachments = effective_attachments,
            .indirect_count_draws    = effective_indirect,
            .shader_stages           = arguments.shader_stages,
            .vertex_input            = arguments.vertex_input,
            .vertex_format           = arguments.vertex_format,
            .format                  = format
        }
    );
}

auto Base_render_pipeline::find_pipeline_for(const Render_pipeline_variant_arguments& arguments) const -> Render_pipeline*
{
    if (m_device == nullptr) {
        return nullptr;
    }
    return find_variant(hash_variant_arguments(arguments, nullptr));
}

auto Base_render_pipeline::get_variant_key(const Render_pipeline_variant_arguments& arguments) const -> uint64_t
{
    return hash_variant_arguments(arguments, nullptr);
}

auto Base_render_pipeline::get_pipeline_for(const Render_pipeline_variant_arguments& arguments) -> Render_pipeline*
{
    if (m_device == nullptr) {
        return nullptr;
    }
    const uint64_t hash = hash_variant_arguments(arguments, nullptr);
    Render_pipeline* const existing = find_variant(hash);
    if (existing != nullptr) {
        return existing;
    }
    Render_pipeline_create_info ci{};
    static_cast<void>(hash_variant_arguments(arguments, &ci));
    return create_variant(hash, ci);
}

auto Base_render_pipeline::find_variant(const uint64_t hash) const -> Render_pipeline*
{
    std::lock_guard<std::mutex> lock{m_mutex};
    const std::unordered_map<uint64_t, std::unique_ptr<Render_pipeline>>::const_iterator i = m_variants.find(hash);
    return (i != m_variants.end()) ? i->second.get() : nullptr;
}

auto Base_render_pipeline::create_variant(const uint64_t hash, const Render_pipeline_create_info& ci) -> Render_pipeline*
{
    // Created outside the lock; a racing creator of the same key loses and its variant is destroyed.
    std::unique_ptr<Render_pipeline> pipeline = std::make_unique<Render_pipeline>(*m_device, ci);
    if (!pipeline->is_valid()) {
        return nullptr;
    }

    Render_pipeline* stored  {nullptr};
    bool             inserted{false};
    {
        std::lock_guard<std::mutex> lock{m_mutex};
        const std::pair<std::unordered_map<uint64_t, std::unique_ptr<Render_pipeline>>::iterator, bool> result = m_variants.emplace(hash, std::move(pipeline));
        stored   = result.first->second.get();
        inserted = result.second;
    }
    // Outside m_mutex: an observer may create pipelines of this base.
    if (inserted) {
        m_device->notify_render_pipeline_created(*this, stored->get_create_info());
    }
    return stored;
}

auto Base_render_pipeline::create_pipeline_like(
    const Render_pipeline_create_info& create_info,
    const Shader_stages* const         shader_stages
) -> Render_pipeline*
{
    if (m_device == nullptr) {
        return nullptr;
    }
    Render_pipeline_create_info ci{create_info};
    ci.shader_stages = shader_stages;
    const uint64_t hash = ci.get_hash();
    Render_pipeline* const existing = find_variant(hash);
    return (existing != nullptr) ? existing : create_variant(hash, ci);
}

auto Base_render_pipeline::find_pipeline_for(
    const Render_pass_format&              format,
    const Shader_stages* const             shader_stages,
    const Vertex_input_state* const        vertex_input,
    const erhe::dataformat::Vertex_format* vertex_format,
    const Front_face_flip                  front_face_flip
) const -> Render_pipeline*
{
    return find_variant(hash_format_key(format, shader_stages, vertex_input, vertex_format, front_face_flip));
}

auto Base_render_pipeline::get_pipeline_for(
    const Render_pass_format&              format,
    const Shader_stages* const             shader_stages,
    const Vertex_input_state* const        vertex_input,
    const erhe::dataformat::Vertex_format* vertex_format,
    const Front_face_flip                  front_face_flip
) -> Render_pipeline*
{
    if (m_device == nullptr) {
        return nullptr;
    }
    const uint64_t hash = hash_format_key(format, shader_stages, vertex_input, vertex_format, front_face_flip);
    Render_pipeline* const existing = find_variant(hash);
    if (existing != nullptr) {
        return existing;
    }
    Render_pipeline_create_info ci{
        .base          = data,
        .shader_stages = shader_stages,
        .vertex_input  = vertex_input,
        .vertex_format = vertex_format
    };
    if (front_face_flip == Front_face_flip::enabled) {
        ci.base.rasterization = ci.base.rasterization.with_winding_flip();
    }
    ci.set_format(format);
    return create_variant(hash, ci);
}

auto Base_render_pipeline::hash_format_key(
    const Render_pass_format&              format,
    const Shader_stages* const             shader_stages,
    const Vertex_input_state* const        vertex_input,
    const erhe::dataformat::Vertex_format* vertex_format,
    const Front_face_flip                  front_face_flip
) const -> uint64_t
{
    const Rasterization_state rasterization = (front_face_flip == Front_face_flip::enabled)
        ? data.rasterization.with_winding_flip()
        : data.rasterization;
    return hash_pipeline_key(
        Pipeline_key{
            .base                    = data,
            .rasterization           = rasterization,
            .color_blend             = data.color_blend,
            .color_blend_attachments = data.color_blend_attachments,
            .indirect_count_draws    = data.indirect_count_draws,
            .shader_stages           = shader_stages,
            .vertex_input            = vertex_input,
            .vertex_format           = vertex_format,
            .format                  = format
        }
    );
}

auto Base_render_pipeline::get_create_info() const -> const Base_render_pipeline_create_info&
{
    return data;
}

} // namespace erhe::graphics
