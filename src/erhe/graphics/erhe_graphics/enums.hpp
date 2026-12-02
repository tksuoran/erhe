#pragma once

#include "erhe_dataformat/dataformat.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits> // enable_if

namespace erhe::graphics {

enum class Vendor : unsigned int {
    Unknown = 0,
    Nvidia  = 1,
    Amd     = 2,
    Intel   = 3
};

// Result of Device::wait_for_displayed_frame (frame pacing FR5 present-wait
// clamp, implementation plan step P2.2).
enum class Present_wait_result : unsigned int {
    displayed   = 0, // the frame is known to have reached the display
    timeout     = 1, // not displayed within the bounded timeout
    unsupported = 2  // no present-wait path: capability tier OFF, headless,
                     // GL backend, or the id predates the current swapchain
};

// Rotation the presentation surface applies to rendered content before it is
// shown (Vulkan VkSurfaceCapabilitiesKHR::currentTransform). On Android a
// landscape-locked app on a portrait-native panel reports rotate_90 / rotate_270;
// the renderer pre-rotates its final pass to match (see Imgui_renderer). Always
// identity on desktop / non-Vulkan backends.
enum class Surface_transform : unsigned int {
    identity   = 0,
    rotate_90  = 1,
    rotate_180 = 2,
    rotate_270 = 3
};

// Colorspace of the window swapchain images (Surface::get_color_space).
enum class Surface_color_space : unsigned int {
    srgb_nonlinear       = 0, // SDR, the display expects sRGB encoded values
    extended_srgb_linear = 1, // scRGB: linear Rec.709, 1.0 is 80 nits, may exceed 1.0
    hdr10_st2084         = 2, // HDR10: Rec.2020 primaries, PQ encoded, 1.0 is 10000 nits
    other                = 3  // Display P3, ...: not produced by erhe shaders
};

// Which kind of swapchain the window prefers (Surface::request_dynamic_range).
enum class Dynamic_range : unsigned int {
    standard = 0,
    high     = 1
};

// How the final pass maps linear Rec.709 shader output (1.0 is SDR white) to
// the window swapchain (Device::get_surface_output_transfer,
// doc/erhe/graphics.md "Surface output transfer").
enum class Output_transfer : unsigned int {
    hardware_srgb   = 0, // _SRGB format: write linear, the hardware encodes
    shader_srgb     = 1, // _UNORM format with an sRGB display: the shader encodes
    extended_linear = 2, // extended_srgb_linear: write linear times the SDR white level
    pq              = 3  // hdr10_st2084: the shader converts to Rec.2020 and PQ encodes
};

enum class Glsl_type
{
    invalid = 0,
    float_,
    float_vec2,
    float_vec3,
    float_vec4,
    // 16-bit floats (GL_EXT_shader_explicit_arithmetic_types_float16 and
    // GL_EXT_shader_16bit_storage): buffer members of the half material
    // record layout (doc/erhe/scene_renderer.md "Material records").
    float16_,
    float16_vec2,
    float16_vec4,
    bool_,
    int_,
    int_vec2,
    int_vec3,
    int_vec4,
    unsigned_int,
    unsigned_int_vec2,
    unsigned_int_vec3,
    unsigned_int_vec4,
    unsigned_int64,
    float_mat_2x2,
    float_mat_3x3,
    float_mat_4x4,
    sampler_1d,
    sampler_2d,
    sampler_3d,
    sampler_cube,
    sampler_1d_shadow,
    sampler_2d_shadow,
    sampler_1d_array,
    sampler_2d_array,
    sampler_buffer,
    sampler_1d_array_shadow,
    sampler_2d_array_shadow,
    sampler_cube_shadow,
    int_sampler_1d,
    int_sampler_2d,
    int_sampler_3d,
    int_sampler_cube,
    int_sampler_1d_array,
    int_sampler_2d_array,
    int_sampler_buffer,
    unsigned_int_sampler_1d,
    unsigned_int_sampler_2d,
    unsigned_int_sampler_3d,
    unsigned_int_sampler_cube,
    unsigned_int_sampler_1d_array,
    unsigned_int_sampler_2d_array,
    unsigned_int_sampler_buffer,
    sampler_cube_map_array,
    sampler_cube_map_array_shadow,
    int_sampler_cube_map_array,
    unsigned_int_sampler_cube_map_array,
    sampler_2d_multisample,
    int_sampler_2d_multisample,
    unsigned_int_sampler_2d_multisample,
    sampler_2d_multisample_array,
    int_sampler_2d_multisample_array,
    unsigned_int_sampler_2d_multisample_array,
    // Load/store images (compute storage images). Only the float rgba 2D
    // form is currently used (atmosphere LUT generation); add more entries
    // here (image_2d_array, image_cube, ...) when other shapes are needed.
    image_2d,
};

enum class Primitive_type : unsigned int
{
    point          = 0,
    line           = 1,
    line_strip     = 2,
    triangle       = 3,
    triangle_strip = 4
};

// Whether a render pipeline can draw the commands of a prepared
// Indirect_count_draw_set (indirect_count_draws.hpp). Metal needs it declared
// at pipeline creation (supportIndirectCommandBuffers), and rejects it for a
// fragment shader with directly bound textures or samplers (dedicated
// Bind_group_layout samplers; texture heap samplers are fine). The other
// backends ignore it.
enum class Indirect_count_draw_support : unsigned int
{
    disabled = 0,
    enabled  = 1
};

enum class Buffer_target : unsigned int
{
    index         = 0,
    vertex        = 1,
    uniform       = 2,
    storage       = 3,
    draw_indirect = 4,
    uniform_texel = 5,
    storage_texel = 6,
    transfer_src  = 7,
    transfer_dst  = 8
};

enum class Texture_type : unsigned int
{
    texture_buffer         = 0,
    texture_1d             = 1,
    texture_2d             = 2,
    texture_2d_array       = 3,
    texture_3d             = 4,
    texture_cube_map       = 5,
    texture_cube_map_array = 6
};

enum class Filter : unsigned int
{
    nearest = 0,
    linear
};

enum class Sampler_mipmap_mode : unsigned int
{
    not_mipmapped = 0,
    nearest,
    linear
};

enum class Sampler_address_mode : unsigned int
{
    repeat = 0,
    clamp_to_edge,
    mirrored_repeat
};

// Which image aspect a sampler reads. Annotated on sampler shader resources
// so the texture heap (and any other code that binds image views as
// descriptors) knows which single aspect to request from a depth+stencil
// texture without having to inspect the texture format. Color is the default
// for non-depth/stencil samplers; depth is for shadow / depth visualization
// samplers; stencil is rare but supported.
enum class Sampler_aspect : unsigned int {
    color   = 0,
    depth   = 1,
    stencil = 2
};

enum class Blend_equation_mode : unsigned int
{
    func_add              = 0,
    func_reverse_subtract = 1,
    func_subtract         = 2,
    max_                  = 3,
    min_                  = 4
};

enum class Blending_factor : unsigned int
{
    zero                     = 0,
    constant_alpha           = 1,
    constant_color           = 2,
    dst_alpha                = 3,
    dst_color                = 4,
    one                      = 5,
    one_minus_constant_alpha = 6,
    one_minus_constant_color = 7,
    one_minus_dst_alpha      = 8,
    one_minus_dst_color      = 9,
    one_minus_src1_alpha     = 10,
    one_minus_src1_color     = 11,
    one_minus_src_alpha      = 12,
    one_minus_src_color      = 13,
    src1_alpha               = 14,
    src1_color               = 15,
    src_alpha                = 16,
    src_alpha_saturate       = 17,
    src_color                = 18
};

enum class Compare_operation : unsigned int
{
    never = 0,
    less,
    equal,
    less_or_equal,
    greater,
    not_equal,
    greater_or_equal,
    always
};

enum class Cull_face_mode : unsigned int
{
    back           = 0,
    front          = 1,
    front_and_back = 2
};

enum class Front_face_direction : unsigned int
{
    ccw = 0,
    cw  = 1
};

enum class Polygon_mode : unsigned int
{
    fill  = 0,
    line  = 1,
    point = 2
};

enum class Shader_type : unsigned int
{
    vertex_shader          = 0,
    fragment_shader        = 1,
    compute_shader         = 2,
    geometry_shader        = 3,
    tess_control_shader    = 4,
    tess_evaluation_shader = 5
};

// Bitmask of pipeline shader stages a descriptor binding is visible to.
// Mirrors VkShaderStageFlags. Vulkan honors it for every binding, Metal for
// dedicated samplers (Bind_group_layout_binding::stage_flags); OpenGL is not
// stage-scoped and ignores it. Combine bits with bitwise
// OR. A binding must include every stage that reads it -- e.g. a sampler
// fetched in the vertex stage (a gl_VertexID-driven shader, or vertex pulling
// via texelFetch) must include 'vertex', otherwise the descriptor is invisible
// there and textureSize()/texture()/texelFetch() read as zero.
class Shader_stage_flags
{
public:
    static constexpr uint32_t none     = 0u;
    static constexpr uint32_t vertex   = 1u << 0;
    static constexpr uint32_t fragment = 1u << 1;
    static constexpr uint32_t geometry = 1u << 2;
    static constexpr uint32_t compute  = 1u << 3;
    static constexpr uint32_t all      = vertex | fragment | geometry | compute;
};

enum class Stencil_face_direction : unsigned int
{
    back           = 0,
    front          = 1,
    front_and_back = 2
};

enum class Stencil_op : unsigned int
{
    zero      = 0,
    decr      = 1,
    decr_wrap = 2,
    incr      = 3,
    incr_wrap = 4,
    invert    = 5,
    keep      = 6,
    replace   = 7
};

// MSAA resolve filter selection. Used for depth/stencil resolve attachments
// where the choice of how to collapse multiple samples to one is not unique
// (color resolves are always averaged and ignore this field).
//
// Capability:
//   - Vulkan: maps to VkResolveModeFlagBits. Spec guarantees only SAMPLE_ZERO
//     for both depth and stencil; query Device_info::supported_*_resolve_modes
//     before relying on the others.
//   - Metal:  maps to MTLMultisampleDepth/StencilResolveFilter. The stencil
//     filter has no min/max/average modes -- those collapse to sample_zero.
//   - OpenGL: glBlitFramebuffer for depth/stencil only supports nearest
//     (effectively sample_zero); other modes also collapse to sample_zero.
enum class Resolve_mode : unsigned int {
    sample_zero = 0, // pick sample index 0; universally supported
    average     = 1, // arithmetic mean; depth + color only, never stencil
    min         = 2, // minimum across samples
    max         = 3  // maximum across samples
};

class Resolve_mode_flag_bit_mask
{
public:
    static constexpr uint32_t none        = 0u;
    static constexpr uint32_t sample_zero = 1u << static_cast<unsigned int>(Resolve_mode::sample_zero);
    static constexpr uint32_t average     = 1u << static_cast<unsigned int>(Resolve_mode::average);
    static constexpr uint32_t min         = 1u << static_cast<unsigned int>(Resolve_mode::min);
    static constexpr uint32_t max         = 1u << static_cast<unsigned int>(Resolve_mode::max);
};

[[nodiscard]] constexpr auto resolve_mode_bit(Resolve_mode mode) -> uint32_t
{
    return 1u << static_cast<unsigned int>(mode);
}

enum class Buffer_usage : unsigned int {
    none          = 0x0000u,
    vertex        = 0x0001u,
    index         = 0x0002u,
    uniform       = 0x0004u,
    storage       = 0x0008u,
    indirect      = 0x0010u,
    uniform_texel = 0x0020u,
    storage_texel = 0x0040u,
    transfer_src  = 0x0100u,
    transfer_dst  = 0x0200u,
    transfer      = 0x0300u,

    // GPU ray tracing (Vulkan VK_KHR_acceleration_structure; only meaningful
    // when Device_info::use_ray_query is true, ignored by other backends).
    // acceleration_structure_storage backs an Acceleration_structure;
    // acceleration_structure_build_input marks vertex/index/instance buffers
    // read by acceleration structure builds; shader_device_address is required
    // on every buffer whose device address the build consumes (build inputs
    // and scratch).
    acceleration_structure_storage     = 0x0400u,
    acceleration_structure_build_input = 0x0800u,
    shader_device_address              = 0x1000u
};

enum class Memory_usage : unsigned int {
    cpu_to_gpu = 0,
    gpu_only   = 1,
    gpu_to_cpu = 2
};

class Memory_allocation_create_flag_bit {
public:
    static constexpr uint64_t memoryless           =  0u;
    static constexpr uint64_t dedicated_allocation =  1u;
    static constexpr uint64_t never_allocate       =  2u;
    static constexpr uint64_t mapped               =  3u;
    static constexpr uint64_t upper_address        =  4u;
    static constexpr uint64_t dont_bind            =  5u;
    static constexpr uint64_t within_budget        =  6u;
    static constexpr uint64_t can_alias            =  7u;
    static constexpr uint64_t strategy_min_memory  =  8u;
    static constexpr uint64_t strategy_min_time    =  9u;
    static constexpr uint64_t strategy_min_offset  = 10u;
};

class Memory_allocation_create_flag_bit_mask {
public:
    static constexpr uint64_t none                 = uint64_t{0};
    static constexpr uint64_t dedicated_allocation = uint64_t{1} << Memory_allocation_create_flag_bit::dedicated_allocation              ;
    static constexpr uint64_t never_allocate       = uint64_t{1} << Memory_allocation_create_flag_bit::never_allocate                    ;
    static constexpr uint64_t mapped               = uint64_t{1} << Memory_allocation_create_flag_bit::mapped                            ;
    static constexpr uint64_t upper_address        = uint64_t{1} << Memory_allocation_create_flag_bit::upper_address                     ;
    static constexpr uint64_t dont_bind            = uint64_t{1} << Memory_allocation_create_flag_bit::dont_bind                         ;
    static constexpr uint64_t within_budget        = uint64_t{1} << Memory_allocation_create_flag_bit::within_budget                     ;
    static constexpr uint64_t can_alias            = uint64_t{1} << Memory_allocation_create_flag_bit::can_alias                         ;
    static constexpr uint64_t strategy_min_memory  = uint64_t{1} << Memory_allocation_create_flag_bit::strategy_min_memory               ;
    static constexpr uint64_t strategy_min_time    = uint64_t{1} << Memory_allocation_create_flag_bit::strategy_min_time                 ;
    static constexpr uint64_t strategy_min_offset  = uint64_t{1} << Memory_allocation_create_flag_bit::strategy_min_offset               ;
};

class Memory_property_flag_bit {
public:
    static constexpr uint64_t host_read         = 0u;
    static constexpr uint64_t host_write        = 1u;
    static constexpr uint64_t host_coherent     = 2u;
    static constexpr uint64_t host_persistent   = 3u;
    static constexpr uint64_t host_cached       = 4u;
    static constexpr uint64_t device_local      = 5u;
    static constexpr uint64_t lazily_allocated  = 6u;
};

class Memory_property_flag_bit_mask {
public:
    static constexpr uint64_t none             = uint64_t{0};
    static constexpr uint64_t host_read        = uint64_t{1} << Memory_property_flag_bit::host_read       ;
    static constexpr uint64_t host_write       = uint64_t{1} << Memory_property_flag_bit::host_write      ;
    static constexpr uint64_t host_coherent    = uint64_t{1} << Memory_property_flag_bit::host_coherent   ;
    static constexpr uint64_t host_persistent  = uint64_t{1} << Memory_property_flag_bit::host_persistent ;
    static constexpr uint64_t host_cached      = uint64_t{1} << Memory_property_flag_bit::host_cached     ;
    static constexpr uint64_t device_local     = uint64_t{1} << Memory_property_flag_bit::device_local    ;
    static constexpr uint64_t lazily_allocated = uint64_t{1} << Memory_property_flag_bit::lazily_allocated;
};

[[nodiscard]] auto get_memory_usage_from_memory_properties(uint64_t memory_property_bit_mask) -> Memory_usage;

enum class Memory_barrier_mask : unsigned int {
    all_barrier_bits                 = 0xFFFFFFFFu,
    atomic_counter_barrier_bit       = 0x00001000u,
    buffer_update_barrier_bit        = 0x00000200u,
    client_mapped_buffer_barrier_bit = 0x00004000u,
    command_barrier_bit              = 0x00000040u,
    element_array_barrier_bit        = 0x00000002u,
    framebuffer_barrier_bit          = 0x00000400u,
    pixel_buffer_barrier_bit         = 0x00000080u,
    query_buffer_barrier_bit         = 0x00008000u,
    shader_image_access_barrier_bit  = 0x00000020u,
    shader_storage_barrier_bit       = 0x00002000u,
    texture_fetch_barrier_bit        = 0x00000008u,
    texture_update_barrier_bit       = 0x00000100u,
    transform_feedback_barrier_bit   = 0x00000800u,
    uniform_barrier_bit              = 0x00000004u,
    vertex_attrib_array_barrier_bit  = 0x00000001u
};

enum class Ring_buffer_usage : unsigned int
{
    None       = 0,
    CPU_write  = 1,
    CPU_read   = 2,
    GPU_access = 3
};

template<typename Enum>
struct Enable_bit_mask_operators
{
    static const bool enable = false;
};

template<typename Enum>
constexpr auto
operator |(Enum lhs, Enum rhs)
-> typename std::enable_if<Enable_bit_mask_operators<Enum>::enable, Enum>::type
{
    using underlying = typename std::underlying_type<Enum>::type;
    return static_cast<Enum> (static_cast<underlying>(lhs) | static_cast<underlying>(rhs));
}

template<typename Enum>
constexpr auto
operator &(Enum lhs, Enum rhs)
-> typename std::enable_if<Enable_bit_mask_operators<Enum>::enable, Enum>::type
{
    using underlying = typename std::underlying_type<Enum>::type;
    return static_cast<Enum> (static_cast<underlying>(lhs) & static_cast<underlying>(rhs));
}

template<> struct Enable_bit_mask_operators<Buffer_usage       > { static const bool enable = true; };
template<> struct Enable_bit_mask_operators<Memory_barrier_mask> { static const bool enable = true; };

[[nodiscard]] auto to_string       (Buffer_usage      usage      ) -> std::string;
[[nodiscard]] auto c_str           (Memory_usage      memory_sage) -> const char*;
[[nodiscard]] auto to_string_memory_allocation_create_flag_bit_mask(uint64_t mask) -> std::string;
[[nodiscard]] auto to_string_memory_property_flag_bit_mask         (uint64_t mask) -> std::string;
[[nodiscard]] auto get_buffer_usage(Buffer_target     target    ) -> Buffer_usage;

[[nodiscard]] auto to_glsl_attribute_type(erhe::dataformat::Format format) -> Glsl_type;
[[nodiscard]] auto glsl_type_c_str(Glsl_type            type) -> const char*;
[[nodiscard]] auto get_dimension  (Glsl_type            type) -> std::size_t;
[[nodiscard]] auto c_str          (Primitive_type       primitive_type) -> const char*;
[[nodiscard]] auto c_str          (Buffer_target        buffer_target) -> const char*;
[[nodiscard]] auto is_indexed     (Buffer_target        buffer_target) -> bool;
[[nodiscard]] auto c_str          (Texture_type         texture_type) -> const char*;
[[nodiscard]] auto c_str          (Filter               filter) -> const char*;
[[nodiscard]] auto c_str          (Sampler_mipmap_mode  sampler_mipmap_mode) -> const char*;
[[nodiscard]] auto c_str          (Sampler_address_mode sampler_address_mode) -> const char*;
[[nodiscard]] auto c_str          (Compare_operation    compare_operation) -> const char*;
[[nodiscard]] auto c_str          (Cull_face_mode       cull_face_mode) -> const char*;
[[nodiscard]] auto c_str          (Front_face_direction front_face_direction) -> const char*;
[[nodiscard]] auto c_str          (Polygon_mode         polygon_mode) -> const char*;
[[nodiscard]] auto c_str          (Stencil_op           stencil_op) -> const char*;
[[nodiscard]] auto c_str          (Shader_type          shader_type) -> const char*;
[[nodiscard]] auto c_str          (Resolve_mode         resolve_mode) -> const char*;
[[nodiscard]] auto c_str          (Sampler_aspect       sampler_aspect) -> const char*;

class Image_usage_flag_bit
{
public:
    static constexpr uint64_t invalid                  = 0;
    static constexpr uint64_t none                     = 1;
    static constexpr uint64_t transfer_src             = 2;
    static constexpr uint64_t transfer_dst             = 3;
    static constexpr uint64_t sampled                  = 4;
    static constexpr uint64_t storage                  = 5;
    static constexpr uint64_t color_attachment         = 6;
    static constexpr uint64_t depth_stencil_attachment = 7;
    static constexpr uint64_t transient_attachment     = 8;
    static constexpr uint64_t input_attachment         = 9;
    static constexpr uint64_t host_transfer            = 10;
    static constexpr uint64_t present                  = 11;

    // Modifier bit: when set on usage_after alongside sampled (or other
    // usage bits), the framework skips the automatic end-of-renderpass
    // barrier that would otherwise transition the attachment for the
    // declared next use. The caller is responsible for inserting an
    // explicit barrier via Device::cmd_texture_barrier() instead.
    static constexpr uint64_t user_synchronized        = 12;

    // Fragment density map attachment (VK_EXT_fragment_density_map). Used by
    // OpenXR fixed foveated rendering: the runtime-owned FDM image controls
    // per-tile render resolution. Maps to VK_IMAGE_USAGE_FRAGMENT_DENSITY_MAP_BIT_EXT.
    static constexpr uint64_t fragment_density_map     = 13;

    // Modifiers for Command_buffer::texture_barrier and for render pass
    // attachment usage_before / usage_after (doc/erhe/graphics.md "Resource
    // barriers"); texture creation ignores them. The stage qualifiers name
    // the shader stages that perform the sampled / storage / input_attachment
    // accesses of a barrier side; without one, those accesses cover every
    // shader stage.
    // discard, on usage_before only, drops the texture's contents (Vulkan
    // oldLayout UNDEFINED) while the rest of usage_before still orders the
    // earlier accesses (sampled | fragment_shader | discard: a target the
    // previous frame sampled, about to be overwritten). The bit positions of
    // the stage qualifiers equal those of Buffer_usage_flag_bit.
    static constexpr uint64_t vertex_shader            = 20;
    static constexpr uint64_t fragment_shader          = 21;
    static constexpr uint64_t compute_shader           = 22;
    static constexpr uint64_t discard                  = 23;
};

class Image_usage_flag_bit_mask
{
public:
    static constexpr uint64_t invalid                  = {0};
    static constexpr uint64_t none                     = uint64_t{1} << Image_usage_flag_bit::none                    ;
    static constexpr uint64_t transfer_src             = uint64_t{1} << Image_usage_flag_bit::transfer_src            ;
    static constexpr uint64_t transfer_dst             = uint64_t{1} << Image_usage_flag_bit::transfer_dst            ;
    static constexpr uint64_t sampled                  = uint64_t{1} << Image_usage_flag_bit::sampled                 ;
    static constexpr uint64_t storage                  = uint64_t{1} << Image_usage_flag_bit::storage                 ;
    static constexpr uint64_t color_attachment         = uint64_t{1} << Image_usage_flag_bit::color_attachment        ;
    static constexpr uint64_t depth_stencil_attachment = uint64_t{1} << Image_usage_flag_bit::depth_stencil_attachment;
    static constexpr uint64_t transient_attachment     = uint64_t{1} << Image_usage_flag_bit::transient_attachment    ;
    static constexpr uint64_t input_attachment         = uint64_t{1} << Image_usage_flag_bit::input_attachment        ;
    static constexpr uint64_t host_transfer            = uint64_t{1} << Image_usage_flag_bit::host_transfer           ;
    static constexpr uint64_t present                  = uint64_t{1} << Image_usage_flag_bit::present                 ;
    static constexpr uint64_t user_synchronized        = uint64_t{1} << Image_usage_flag_bit::user_synchronized       ;
    static constexpr uint64_t fragment_density_map     = uint64_t{1} << Image_usage_flag_bit::fragment_density_map    ;
    static constexpr uint64_t vertex_shader            = uint64_t{1} << Image_usage_flag_bit::vertex_shader           ;
    static constexpr uint64_t fragment_shader          = uint64_t{1} << Image_usage_flag_bit::fragment_shader         ;
    static constexpr uint64_t compute_shader           = uint64_t{1} << Image_usage_flag_bit::compute_shader          ;
    static constexpr uint64_t discard                  = uint64_t{1} << Image_usage_flag_bit::discard                 ;
    static constexpr uint64_t shader_stages            = vertex_shader | fragment_shader | compute_shader;
};

// The accesses of one side of Command_buffer::buffer_barrier
// (doc/erhe/graphics.md "Resource barriers"). Distinct from Buffer_usage,
// which declares at creation what a buffer may be used for: these bits name
// what one recorded access does. Same shape as Image_usage_flag_bit: invalid
// is the empty mask, none (no earlier access, usage_before only) is bit 1.
// The stage qualifiers (vertex_shader, fragment_shader, compute_shader) name
// the shader stages of the uniform, storage_read, storage_write and
// acceleration_structure_read accesses of the same side; without one those
// accesses cover every shader stage. indirect takes no qualifier: argument
// reads cover draws and dispatches.
class Buffer_usage_flag_bit
{
public:
    static constexpr uint64_t invalid                            = 0;
    static constexpr uint64_t none                               = 1;
    static constexpr uint64_t vertex                             = 2;  // vertex attribute fetch
    static constexpr uint64_t index                              = 3;  // index fetch
    static constexpr uint64_t indirect                           = 4;  // draw / dispatch arguments, draw counts
    static constexpr uint64_t uniform                            = 5;
    static constexpr uint64_t storage_read                       = 6;
    static constexpr uint64_t storage_write                      = 7;
    static constexpr uint64_t transfer_src                       = 8;
    static constexpr uint64_t transfer_dst                       = 9;
    static constexpr uint64_t host_read                          = 10;
    static constexpr uint64_t host_write                         = 11;
    static constexpr uint64_t acceleration_structure_build_input = 12; // vertex / index / instance input of a build
    static constexpr uint64_t acceleration_structure_read        = 13; // ray queries, top level builds reading bottom levels
    static constexpr uint64_t acceleration_structure_write       = 14; // the structure a build writes
    static constexpr uint64_t vertex_shader                      = 20;
    static constexpr uint64_t fragment_shader                    = 21;
    static constexpr uint64_t compute_shader                     = 22;
};

class Buffer_usage_flag_bit_mask
{
public:
    static constexpr uint64_t invalid                            = {0};
    static constexpr uint64_t none                               = uint64_t{1} << Buffer_usage_flag_bit::none                              ;
    static constexpr uint64_t vertex                             = uint64_t{1} << Buffer_usage_flag_bit::vertex                            ;
    static constexpr uint64_t index                              = uint64_t{1} << Buffer_usage_flag_bit::index                             ;
    static constexpr uint64_t indirect                           = uint64_t{1} << Buffer_usage_flag_bit::indirect                          ;
    static constexpr uint64_t uniform                            = uint64_t{1} << Buffer_usage_flag_bit::uniform                           ;
    static constexpr uint64_t storage_read                       = uint64_t{1} << Buffer_usage_flag_bit::storage_read                      ;
    static constexpr uint64_t storage_write                      = uint64_t{1} << Buffer_usage_flag_bit::storage_write                     ;
    static constexpr uint64_t transfer_src                       = uint64_t{1} << Buffer_usage_flag_bit::transfer_src                      ;
    static constexpr uint64_t transfer_dst                       = uint64_t{1} << Buffer_usage_flag_bit::transfer_dst                      ;
    static constexpr uint64_t host_read                          = uint64_t{1} << Buffer_usage_flag_bit::host_read                         ;
    static constexpr uint64_t host_write                         = uint64_t{1} << Buffer_usage_flag_bit::host_write                        ;
    static constexpr uint64_t acceleration_structure_build_input = uint64_t{1} << Buffer_usage_flag_bit::acceleration_structure_build_input;
    static constexpr uint64_t acceleration_structure_read        = uint64_t{1} << Buffer_usage_flag_bit::acceleration_structure_read       ;
    static constexpr uint64_t acceleration_structure_write       = uint64_t{1} << Buffer_usage_flag_bit::acceleration_structure_write      ;
    static constexpr uint64_t vertex_shader                      = uint64_t{1} << Buffer_usage_flag_bit::vertex_shader                     ;
    static constexpr uint64_t fragment_shader                    = uint64_t{1} << Buffer_usage_flag_bit::fragment_shader                   ;
    static constexpr uint64_t compute_shader                     = uint64_t{1} << Buffer_usage_flag_bit::compute_shader                    ;
    static constexpr uint64_t shader_stages                      = vertex_shader | fragment_shader | compute_shader;
};

// Where the accesses of usage_before of a resource barrier were recorded
// (doc/erhe/graphics.md "Resource barriers").
enum class Barrier_scope : unsigned int {
    // Earlier in the command buffer the barrier is recorded into.
    command_buffer,
    // In work submitted to the queue before the command buffer the barrier
    // is recorded into: another command buffer, possibly recorded by another
    // thread. Also covers earlier work of the same command buffer.
    earlier_submissions
};

// Mip levels and array layers of a texture, relative to the texture (a
// texture view counts from its own base level and layer). remaining as a
// count extends the range to the texture's last level / layer; the default
// range is the whole texture.
class Texture_subresource_range
{
public:
    static constexpr uint32_t remaining = 0xffffffffu;

    uint32_t base_level {0};
    uint32_t level_count{remaining};
    uint32_t base_layer {0};
    uint32_t layer_count{remaining};
};

enum class Image_layout : unsigned int {
    undefined,
    general,
    shader_read_only_optimal,
    transfer_dst_optimal,
    transfer_src_optimal,
    color_attachment_optimal,
    depth_stencil_attachment_optimal,
    depth_stencil_read_only_optimal,
    fragment_density_map_optimal,
    present_src
};

enum class Message_severity : unsigned int {
    verbose = 0,
    info    = 1,
    warning = 2,
    error   = 3
};

[[nodiscard]] auto c_str(Message_severity message_severity) -> const char*;
[[nodiscard]] auto c_str(Surface_color_space color_space) -> const char*;
[[nodiscard]] auto c_str(Output_transfer     output_transfer) -> const char*;
[[nodiscard]] auto c_str(Dynamic_range       dynamic_range) -> const char*;
[[nodiscard]] auto c_str(Barrier_scope    barrier_scope   ) -> const char*;

} // namespace erhe::graphics
