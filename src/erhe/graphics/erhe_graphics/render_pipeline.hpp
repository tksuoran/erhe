#pragma once

#include "erhe_dataformat/dataformat.hpp"
#include "erhe_graphics/state/color_blend_state.hpp"
#include "erhe_graphics/state/depth_stencil_state.hpp"
#include "erhe_graphics/state/input_assembly_state.hpp"
#include "erhe_graphics/state/multisample_state.hpp"
#include "erhe_graphics/state/rasterization_state.hpp"
#include "erhe_graphics/state/viewport_state.hpp"
#include "erhe_utility/debug_label.hpp"

#include <array>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace erhe::dataformat {
    class Vertex_format;
}

namespace erhe::graphics {

class Bind_group_layout;
class Device;
class Render_pass;
class Render_pass_descriptor;
class Shader_stages;
class Vertex_input_state;

inline constexpr std::size_t max_color_blend_attachment_count = 4;

// One blend state per color attachment; nullptr: the pipeline's color_blend.
using Color_blend_attachments = std::array<const Color_blend_state*, max_color_blend_attachment_count>;

class Base_render_pipeline_create_info
{
public:
    erhe::utility::Debug_label  debug_label         {};

    Input_assembly_state        input_assembly      {};
    Multisample_state           multisample         {};
    Viewport_depth_range_state  viewport_depth_range{};
    Rasterization_state         rasterization       {};
    Depth_stencil_state         depth_stencil       {};
    const Bind_group_layout*    bind_group_layout   {nullptr};
    const Color_blend_state*    color_blend         {nullptr};
    // Per color attachment: a non-null entry replaces color_blend for that
    // attachment (needs Device_info::independent_blend). The blend constant
    // is color_blend's for every attachment.
    Color_blend_attachments     color_blend_attachments{};
    Indirect_count_draw_support indirect_count_draws{Indirect_count_draw_support::disabled};

    [[nodiscard]] auto get_color_blend(std::size_t color_attachment) const -> const Color_blend_state&;
    [[nodiscard]] auto has_color_blend_attachments() const -> bool;
};

// The attachment formats of a render pass, values only (outlives the pass).
class Render_pass_format
{
public:
    unsigned int                            color_attachment_count   {0};
    std::array<erhe::dataformat::Format, 4> color_attachment_formats {};
    erhe::dataformat::Format                depth_attachment_format  {erhe::dataformat::Format::format_undefined};
    erhe::dataformat::Format                stencil_attachment_format{erhe::dataformat::Format::format_undefined};
    unsigned int                            sample_count             {1};
    uint32_t                                view_mask                {0};
    bool                                    fragment_density_map     {false};
};

[[nodiscard]] auto make_render_pass_format(const Render_pass_descriptor& descriptor) -> Render_pass_format;

enum class Front_face_flip : unsigned int
{
    disabled = 0,
    enabled
};

// face_culling disabled drops face culling from a variant only (glTF material.doubleSided).
enum class Face_culling : unsigned int
{
    base = 0,
    disabled
};

class Render_pipeline_create_info
{
public:
    // Helper: populate format fields from a Render_pass_descriptor
    void set_format_from_render_pass(const Render_pass_descriptor& desc);
    void set_format                 (const Render_pass_format& format);

    [[nodiscard]] auto get_hash() const -> uint64_t;

    Base_render_pipeline_create_info        base;

    const Shader_stages*                    shader_stages{nullptr};
    const Vertex_input_state*               vertex_input {nullptr};
    const erhe::dataformat::Vertex_format*  vertex_format{nullptr};

    // Render pass format compatibility
    unsigned int                            color_attachment_count   {0};
    std::array<erhe::dataformat::Format, 4> color_attachment_formats {};
    erhe::dataformat::Format                depth_attachment_format  {erhe::dataformat::Format::format_undefined};
    erhe::dataformat::Format                stencil_attachment_format{erhe::dataformat::Format::format_undefined};
    unsigned int                            sample_count             {1};
    // VK_KHR_multiview viewMask on the subpass. 0 = single view (default).
    // The pipeline's compatibility render pass uses this same mask; Vulkan
    // requires it to match the in-use render pass exactly, otherwise the
    // driver silently runs the pipeline in single-view mode and only view 0
    // receives the broadcast draws.
    uint32_t                                view_mask                {0};
    // VK_EXT_fragment_density_map: presence of an FDM attachment in the
    // in-use render pass must match the pipeline's compatibility render pass
    // for the pipeline to be render-pass-compatible per
    // VK_EXT_fragment_density_map. The actual FDM texture is not part of the
    // pipeline; only its presence (boolean) participates in format
    // compatibility, and only on the Vulkan backend. set_format_from_render_pass
    // derives this from desc.fragment_density_map_texture != nullptr.
    bool                                    fragment_density_map     {false};
};

class Render_pipeline_impl;

class Render_pipeline
{
public:
    Render_pipeline (Device& device, const Render_pipeline_create_info& create_info);
    ~Render_pipeline() noexcept;
    Render_pipeline (const Render_pipeline&) = delete;
    void operator=  (const Render_pipeline&) = delete;
    Render_pipeline (Render_pipeline&& other) noexcept;
    auto operator=  (Render_pipeline&& other) noexcept -> Render_pipeline&;

    [[nodiscard]] auto get_impl       () -> Render_pipeline_impl&;
    [[nodiscard]] auto get_impl       () const -> const Render_pipeline_impl&;
    [[nodiscard]] auto get_debug_label() const -> erhe::utility::Debug_label;
    [[nodiscard]] auto is_valid       () const -> bool;

    // Access to the create info for OpenGL state tracker and debug
    [[nodiscard]] auto get_create_info() const -> const Render_pipeline_create_info&;

private:
    Render_pipeline_create_info           m_create_info;
    std::unique_ptr<Render_pipeline_impl> m_impl;
};

// The arguments of a variant lookup by render pass (Base_render_pipeline::get_pipeline_for()).
class Render_pipeline_variant_arguments
{
public:
    const Render_pass_descriptor*          render_pass_desc       {nullptr};
    // Used when the base pipeline has no color_blend of its own.
    const Color_blend_state*               color_blend            {nullptr};
    const Shader_stages*                   shader_stages          {nullptr};
    const Vertex_input_state*              vertex_input           {nullptr};
    const erhe::dataformat::Vertex_format* vertex_format          {nullptr};
    Front_face_flip                        front_face_flip        {Front_face_flip::disabled};
    Face_culling                           face_culling           {Face_culling::base};
    // enabled: the variant can draw prepared indirect count draws whatever the base declares.
    Indirect_count_draw_support            indirect_count_draws   {Indirect_count_draw_support::disabled};
    // Replaces the base pipeline's color_blend_attachments when given.
    const Color_blend_attachments*         color_blend_attachments{nullptr};

    [[nodiscard]] auto operator==(const Render_pipeline_variant_arguments& other) const -> bool = default;
};

class Base_render_pipeline;

// Registered with Device::add_render_pipeline_observer(). Creation-time calls
// only, on the thread that creates or destroys; a draw calls nothing.
class IRender_pipeline_observer
{
public:
    virtual ~IRender_pipeline_observer() noexcept = default;

    // Once per variant stored in base. create_info is valid during the call.
    virtual void on_render_pipeline_created(Base_render_pipeline& base, const Render_pipeline_create_info& create_info) = 0;

    // base and its variants are about to go (destruction, or a move from / onto it).
    virtual void on_base_render_pipeline_destroyed(Base_render_pipeline& base) = 0;
};

// Base_render_pipeline: stores pipeline state without format info.
// Creates the actual Render_pipeline on first use, reading format info
// from the active render pass. Caches variants for different formats.
class Base_render_pipeline
{
public:
    Base_render_pipeline();
    Base_render_pipeline(Device& device, const Base_render_pipeline_create_info& create_info);
    ~Base_render_pipeline() noexcept;
    Base_render_pipeline(const Base_render_pipeline&) = delete;
    void operator=(const Base_render_pipeline&) = delete;
    Base_render_pipeline(Base_render_pipeline&& other) noexcept;
    auto operator=(Base_render_pipeline&& other) noexcept -> Base_render_pipeline&;

    // Get or create a graphics pipeline for the given render pass format.
    // Call this during rendering when the render pass is active.
    // front_face_flip requests a variant with front_face_direction inverted
    // (CCW<->CW) relative to the base rasterization state; used to render
    // meshes whose world transform has a negative determinant (mirrored
    // geometry reverses apparent triangle winding). The variant is cached
    // alongside the non-flipped one because Render_pipeline_create_info::get_hash()
    // covers the rasterization state.
    [[nodiscard]] auto get_pipeline_for(
        const Render_pass_descriptor&          render_pass_desc,
        const Color_blend_state*               color_blend,
        const Shader_stages*                   shader_stages,
        const Vertex_input_state*              vertex_input,
        const erhe::dataformat::Vertex_format* vertex_format,
        bool                                   front_face_flip     = false,
        // glTF material.doubleSided: render both faces of the surface. Drops
        // face culling from this variant only, leaving the base pipeline's
        // cull face mode and winding untouched.
        bool                                   disable_face_culling = false,
        // enabled: this variant can draw prepared indirect count draws
        // (Base_render_pipeline_create_info::indirect_count_draws), whatever
        // the base pipeline declares; disabled keeps the base's choice.
        Indirect_count_draw_support            indirect_count_draws = Indirect_count_draw_support::disabled,
        // Replaces the base pipeline's color_blend_attachments when given.
        const Color_blend_attachments*         color_blend_attachments = nullptr
    ) -> Render_pipeline*;

    // Creates the variant when missing. Any thread.
    [[nodiscard]] auto get_pipeline_for(const Render_pipeline_variant_arguments& arguments) -> Render_pipeline*;

    // Null when the variant does not exist; creates nothing. Any thread.
    [[nodiscard]] auto find_pipeline_for(const Render_pipeline_variant_arguments& arguments) const -> Render_pipeline*;

    // The key of the variant get_pipeline_for() finds or creates for arguments: equal for arguments of one variant. Any thread.
    [[nodiscard]] auto get_variant_key(const Render_pipeline_variant_arguments& arguments) const -> uint64_t;

    // Null when the variant does not exist; creates nothing. Any thread.
    [[nodiscard]] auto find_pipeline_for(
        const Render_pass_format&              format,
        const Shader_stages*                   shader_stages,
        const Vertex_input_state*              vertex_input,
        const erhe::dataformat::Vertex_format* vertex_format,
        Front_face_flip                        front_face_flip
    ) const -> Render_pipeline*;

    // Creates the variant when missing. Any thread; the same key gives the
    // same variant as the Render_pass_descriptor overload.
    [[nodiscard]] auto get_pipeline_for(
        const Render_pass_format&              format,
        const Shader_stages*                   shader_stages,
        const Vertex_input_state*              vertex_input,
        const erhe::dataformat::Vertex_format* vertex_format,
        Front_face_flip                        front_face_flip
    ) -> Render_pipeline*;

    // The variant of create_info with shader_stages in place of its stages: the
    // object get_pipeline_for() finds for the same arguments, created when
    // missing. Any thread.
    [[nodiscard]] auto create_pipeline_like(
        const Render_pipeline_create_info& create_info,
        const Shader_stages*               shader_stages
    ) -> Render_pipeline*;

    [[nodiscard]] auto get_create_info() const -> const Base_render_pipeline_create_info&;

    // Direct access to the create info for reading topology etc.
    Base_render_pipeline_create_info data;

private:
    void notify_destroyed() noexcept;

    [[nodiscard]] auto hash_variant_arguments(const Render_pipeline_variant_arguments& arguments, Render_pipeline_create_info* create_info) const -> uint64_t;
    [[nodiscard]] auto find_variant   (uint64_t hash) const -> Render_pipeline*;
    [[nodiscard]] auto create_variant (uint64_t hash, const Render_pipeline_create_info& create_info) -> Render_pipeline*;
    [[nodiscard]] auto hash_format_key(
        const Render_pass_format&              format,
        const Shader_stages*                   shader_stages,
        const Vertex_input_state*              vertex_input,
        const erhe::dataformat::Vertex_format* vertex_format,
        Front_face_flip                        front_face_flip
    ) const -> uint64_t;

    Device*                                                        m_device{nullptr};
    mutable std::mutex                                             m_mutex;
    std::unordered_map<uint64_t, std::unique_ptr<Render_pipeline>> m_variants;
};

} // namespace erhe::graphics
