#pragma once

#include "erhe_graphics/build_statistics.hpp"
#include "erhe_graphics/enums.hpp"
#include "erhe_graphics/fragment_invocation_capture.hpp"
#include "erhe_graphics/ring_buffer_range.hpp"
#include "erhe_math/coordinate_conventions.hpp"
#include "erhe_utility/debug_label.hpp"

#include <array>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

struct Graphics_config;

namespace erhe::frame_pacing { class Frame_time_recorder; }
namespace erhe::window       { class Context_window; }

namespace erhe::graphics {

class Display_refresh_report;
class Display_refresh_resolver;
class Present_calibration;
class Present_calibration_state;
class Present_calibration_summary;
class Present_calibration_store;
enum class Present_path : unsigned int;

// Device::get_upload_staging_usage(): the capped upload staging behind
// Device::allocate_upload_staging (doc/erhe/ring_buffer_memory.md
// "Upload staging cap").
class Upload_staging_usage
{
public:
    std::size_t capacity_byte_count{0}; // the staging ring's size (0 before the first request)
    std::size_t bytes_in_use       {0}; // unretired staged bytes, ring plus oversize buffer
    std::size_t high_water_bytes   {0}; // largest bytes_in_use since the device was created
    std::size_t refused_count      {0}; // requests that found no room and waited
    std::size_t oversize_count     {0}; // requests larger than the cap, served by a one-shot buffer
};

class Format_properties
{
public:
    bool                 supported{false};

    // These are all texture_2d
    bool                 color_renderable{false};
    bool                 depth_renderable{false};
    bool                 stencil_renderable{false};
    bool                 filter{false};
    bool                 framebuffer_blend{false};

    int                  red_size        {0};
    int                  green_size      {0};
    int                  blue_size       {0};
    int                  alpha_size      {0};
    int                  depth_size      {0};
    int                  stencil_size    {0};
    int                  image_texel_size{0};

    // Ascending; includes 1 for every supported format.
    std::vector<int>     texture_2d_sample_counts{};
    int                  texture_2d_array_max_width{0};
    int                  texture_2d_array_max_height{0};
    int                  texture_2d_array_max_layers{0};

    // These are all texture_2d
    std::vector<int64_t> sparse_tile_x_sizes{};
    std::vector<int64_t> sparse_tile_y_sizes{};
    std::vector<int64_t> sparse_tile_z_sizes{};
};

class Blit_command_encoder;
class Command_buffer;
class Command_encoder;
class Compute_command_encoder;
class Base_render_pipeline;
class Device;
class IRender_pipeline_observer;
class Render_command_encoder;
class Render_pass;
class Render_pipeline;
class Render_pipeline_create_info;
class Ring_buffer;
class Sampler;
class Shader_monitor;
class Shader_source_cache;
class Shader_stages_create_info;
class Shader_variant_report;
class Spirv_cache;
class Surface;
class Surface_create_info;
class Swapchain;
class Texture;
class Vulkan_external_creators;

// Backend-neutral GPU and OS-platform handles needed by external integrations
// (notably OpenXR) to fill XrGraphicsBinding*KHR structs. Each backend
// populates only the fields relevant to it; the other fields stay zero.
// All handles are integer-typed or void* so this header pulls in no Vulkan,
// WGL or Wayland headers.
class Native_device_handles
{
public:
    // Vulkan backend
    uint64_t vk_instance           {0}; // VkInstance
    uint64_t vk_physical_device    {0}; // VkPhysicalDevice
    uint64_t vk_device             {0}; // VkDevice
    uint32_t vk_queue_family_index {0};
    uint32_t vk_queue_index        {0};

    // OpenGL Win32 backend
    void*    gl_hdc                {nullptr}; // HDC
    void*    gl_hglrc              {nullptr}; // HGLRC

    // OpenGL Wayland backend
    void*    gl_wl_display         {nullptr}; // struct wl_display*

    // OpenGL Xlib backend (currently unused; reserved for future Linux X11 path)
    void*    gl_xlib_display       {nullptr}; // Display*
    uint32_t gl_xlib_visualid      {0};
    void*    gl_glx_fb_config      {nullptr}; // GLXFBConfig
    void*    gl_glx_drawable       {nullptr}; // GLXDrawable
    void*    gl_glx_context        {nullptr}; // GLXContext
};

static constexpr unsigned int format_flag_require_depth     = 0x01u;
static constexpr unsigned int format_flag_require_stencil   = 0x02u;
static constexpr unsigned int format_flag_prefer_accuracy   = 0x04u;
static constexpr unsigned int format_flag_prefer_filterable = 0x08u;

// Image_layout is defined in enums.hpp

// Frame pacing capability tier (doc/frame_pacing/capability_tiers.md,
// implementation plan P4.2). Resolved once at device init; see
// Device::get_frame_pacing_tier.
enum class Frame_pacing_tier : unsigned int {
    off        = 0, // no pacing (forced off, or no usable method)
    slop_servo = 1, // tier S: backpressure slop servo, plain FIFO required
    full       = 2  // tier W: full pacer (present id + wait + timing)
};

enum class Texture_heap_path : unsigned int {
    opengl_bindless_textures,   // GL_ARB_bindless_texture: sampler2D(uvec2_handle)
    opengl_sampler_array,       // OpenGL non-bindless: s_texture[handle.x] array
    metal_argument_buffer,      // Metal argument buffers
    vulkan_descriptor_indexing, // Vulkan: erhe_texture_heap[] at set 1 + assigned samplers at set 0
    vulkan_sampler_array        // Vulkan without descriptor indexing: erhe_texture_heap[texture_heap_size] at set 1
};

// How a draw names its per-draw record (the primitive record of
// erhe::scene_renderer, indexed by the GLSL preamble's ERHE_PRIMITIVE_INDEX;
// doc/erhe/graphics.md "Draw records: ERHE_DRAW_ID and
// ERHE_PRIMITIVE_INDEX"). Resolved once at device init.
enum class Record_indexing : unsigned int {
    // ERHE_PRIMITIVE_INDEX is ERHE_DRAW_ID, the command's position in its
    // multi-draw; indirect commands keep first_instance 0.
    draw_position = 0,
    // ERHE_PRIMITIVE_INDEX is the instance index that carries the command's
    // first_instance (Vulkan and Metal gl_InstanceIndex, GL
    // gl_BaseInstance(ARB) + gl_InstanceID), so a command can name any
    // record of the bound range. The only choice on Metal.
    first_instance = 1
};

[[nodiscard]] auto c_str(Record_indexing record_indexing) -> const char*;

class Device_info
{
public:
    Vendor vendor{Vendor::Unknown};

    // Human-readable backend API identifier for diagnostics and window title.
    // Example: "OpenGL 4.5 Core", "Vulkan 1.3.0 VK_DRIVER_ID_MOLTENVK",
    // "Metal (Apple M1)", "Null".
    std::string api_info;

    int  glsl_version           {0};

#if defined(ERHE_GRAPHICS_API_OPENGL)
    int  gl_version             {0};
    bool core_profile           {false};
    bool compatibility_profile  {false};
    bool forward_compatible     {false};
#endif
#if defined(ERHE_GRAPHICS_API_VULKAN)
    uint32_t vulkan_api_version {0}; // the version in use: 1.1, 1.2 or 1.3 (doc/erhe/vulkan_backend.md "Version and requirements")
    uint32_t vulkan_driver_id   {0};

    // Reflect VkPhysicalDeviceMultiviewFeatures (VK_KHR_multiview, promoted
    // to Vulkan 1.1 core). Set when the corresponding feature was advertised
    // by the physical device and enabled on VkDevice creation.
    bool     multiview                              {false};
    bool     multiview_geometry_shader              {false};
    bool     multiview_tessellation_shader          {false};

    // Reflect VkPhysicalDeviceMultiviewProperties (Vulkan 1.1 core). Spec
    // minimum for max_multiview_view_count is 6.
    uint32_t max_multiview_view_count               {0};
    uint32_t max_multiview_instance_index           {0};

    // Reflect VkPhysicalDeviceFragmentDensityMapFeaturesEXT
    // (VK_EXT_fragment_density_map). Drives OpenXR fixed foveated rendering.
    // True only when the device advertises and enables BOTH fragmentDensityMap
    // AND fragmentDensityMapNonSubsampledImages: the core (non-subsampled) FFR
    // path attaches the FDM to non-subsampled runtime swapchain color images,
    // which requires the non-subsampled feature.
    bool     fragment_density_map                   {false};
#endif

    // Shader arithmetic and storage types (doc/plans/shader_fp16.md). The
    // GLSL preamble emits the matching #extension directive and ERHE_HAS_*
    // define for each flag that is set (shader_stages_create_info.cpp).
    // Vulkan: VkPhysicalDeviceShaderFloat16Int8Features, set when the feature
    // was advertised and enabled on VkDevice creation. Metal: both true; MSL
    // has native half and char, which SPIRV-Cross emits for SPIR-V Float16
    // and Int8 types. OpenGL: false.
    bool shader_float16{false};
    bool shader_int8   {false};

    // fp16 float controls: whether the device can flush fp16 denormals to
    // zero, preserve them, and round to nearest even / toward zero. The
    // shaders set no execution mode, so the device default applies; the fp16
    // path gates (doc/plans/shader_fp16.md G-dark) read these to know what to
    // expect. Vulkan: VkPhysicalDeviceFloatControlsProperties
    // (VK_KHR_shader_float_controls, core in Vulkan 1.2); a driver may report
    // both denormal modes and still default to flushing. Metal: the modes are
    // fixed, not selectable; Apple GPUs preserve fp16 denormals and round to
    // nearest even (measured on Apple M4 Pro under both MSL math modes), so
    // denorm_preserve and rounding_mode_rte are true and the other two
    // false. OpenGL: false.
    bool shader_denorm_flush_to_zero_float16{false};
    bool shader_denorm_preserve_float16     {false};
    bool shader_rounding_mode_rte_float16   {false};
    bool shader_rounding_mode_rtz_float16   {false};

    // 16-bit types in each SPIR-V storage class. Vulkan:
    // VkPhysicalDevice16BitStorageFeatures (VK_KHR_16bit_storage, promoted
    // to Vulkan 1.1). Metal: half is a native MSL type in device and constant
    // buffers and in stage inputs and outputs, which SPIRV-Cross emits for
    // those storage classes, so the three are true; storage_push_constant_16
    // is false because the Metal backends bind no push constants
    // (SPIRV-Cross would lower a push constant block to a buffer nothing
    // binds). OpenGL: false.
    bool storage_buffer_16bit_access            {false};
    bool uniform_and_storage_buffer_16bit_access{false};
    bool storage_push_constant_16               {false};
    bool storage_input_output_16                {false};

    bool use_clip_control            {false};
    bool use_clip_distance           {true};  // shaderClipDistance / gl_ClipDistance
    // Rasterization_state::depth_clamp_enable is honoured. Vulkan: the
    // depthClamp device feature (enabled whenever the physical device has it);
    // OpenGL (core since 3.2) and Metal always support it.
    bool use_depth_clamp             {true};
    // Blending_factor::constant_alpha / one_minus_constant_alpha are valid as
    // color (rgb) blend factors. Vulkan: false only on a portability-subset
    // device whose constantAlphaColorBlendFactors feature is false (MoltenVK);
    // OpenGL and Metal always support them.
    bool use_constant_alpha_color_blend_factors{true};
    // Base_render_pipeline_create_info::color_blend_attachments is honoured.
    // Vulkan: the independentBlend device feature; OpenGL and Metal always.
    bool independent_blend           {true};
    erhe::math::Coordinate_conventions coordinate_conventions;
    bool use_direct_state_access     {false};
    bool use_binary_shaders          {false};
    bool use_integer_polygon_ids     {false};
    Texture_heap_path texture_heap_path{Texture_heap_path::opengl_sampler_array};

    // Helper queries
    [[nodiscard]] auto uses_bindless_texture       () const -> bool {
        return texture_heap_path == Texture_heap_path::opengl_bindless_textures;
    }

    bool use_sparse_texture          {false};
    bool use_persistent_buffers      {false};
    bool use_multi_draw_indirect_core{false};
    bool use_multi_draw_indirect_arb {false};
    bool emulate_multi_draw_indirect {false};
    // Render_command_encoder::multi_draw_indexed_primitives_indirect_count()
    // is available: a multi-draw whose draw count the GPU reads from a
    // buffer. Vulkan: VK_KHR_draw_indirect_count enabled (which enables the
    // drawIndirectCount feature) on a device with native multi-draw
    // indirect; OpenGL: 4.6 (glMultiDrawElementsIndirectCount); false on
    // Metal and the null device.
    bool use_draw_indirect_count     {false};
    // Fragment shaders may write and atomically modify storage buffers.
    // Vulkan: the fragmentStoresAndAtomics feature (enabled when the
    // physical device has it); Metal: always; OpenGL: 4.3+ with fragment
    // shader storage blocks; false on the null device. The raster occlusion
    // test (doc/plans/occlusion_culling.md) needs it.
    bool fragment_stores_and_atomics {false};
    // Fragment invocations per pipeline can be captured
    // (Device::request_fragment_invocation_capture()). Vulkan: the
    // pipelineStatisticsQuery and hostQueryReset features; false elsewhere.
    bool pipeline_statistics_query   {false};
    // Compute shaders and shader storage buffers are required on every
    // backend (OpenGL requires 4.5 at device creation); there are no
    // capability flags for them and no fallback paths.

    // GPU ray tracing via ray queries: Acceleration_structure creation/builds
    // and Binding_type::acceleration_structure /
    // Compute_command_encoder::set_acceleration_structure are functional.
    // Vulkan sets this when VK_KHR_acceleration_structure + VK_KHR_ray_query
    // (+ bufferDeviceAddress) were enabled on the device; Metal when
    // MTL::Device::supportsRaytracing() (ray query GLSL lowers to MSL
    // intersection_query via SPIRV-Cross); false on GL / Null.
    bool use_ray_query               {false};

    // The device accepts SPIR-V modules declaring
    // SPV_KHR_relaxed_extended_instruction, which glslang emits when
    // NonSemantic.Shader.DebugInfo.100 needs forward references (large
    // shaders). Vulkan sets this when the
    // VK_KHR_shader_relaxed_extended_instruction feature was enabled; false
    // elsewhere. Without it shaders compile with no non-semantic debug info
    // (doc/erhe/graphics.md "SPIR-V debug info").
    bool shader_relaxed_extended_instruction {false};

    // The device supports ray query but use_ray_query was forced off because
    // Xcode's GPU frame-capture layer (GPUToolsCapture) is loaded - it
    // intermittently crashes every acceleration structure command encoder
    // (Metal only). UI uses this to explain WHY ray tracing features are
    // unavailable and how to get them back (scheme GPU Frame Capture =
    // Disabled, or metal.disable_gpu_frame_capture in erhe_graphics.json).
    bool ray_query_disabled_by_capture_layer{false};

    // VK_KHR_ray_tracing_position_fetch on top of use_ray_query: ray query
    // shaders can read the committed triangle's object-space vertex positions
    // (GL_EXT_ray_tracing_position_fetch), and bottom level acceleration
    // structures are built with the data-access flag. Never true without
    // use_ray_query. Always false on Metal (SPIRV-Cross has no MSL lowering
    // for it); consumers must provide a buffer-fetch fallback path.
    bool use_ray_tracing_position_fetch{false};
    // VK_EXT_conservative_rasterization present: pipelines may set
    // Rasterization_state::conservative_enable (ignored elsewhere).
    bool use_conservative_rasterization{false};
    // Draws may start at a non-zero base instance: GL 4.2 /
    // ARB_base_instance, Vulkan drawIndirectFirstInstance (a non-zero
    // base_instance in a Draw_*_indirect_command).
    bool use_base_instance           {false};
    // What ERHE_PRIMITIVE_INDEX reads: first_instance needs use_base_instance
    // and, on GL, gl_BaseInstance (GLSL 4.60 or ARB_shader_draw_parameters).
    Record_indexing record_indexing  {Record_indexing::draw_position};
    bool use_clear_texture           {false};
    bool use_texture_view            {false};
    bool use_debug_output            {false}; // GL 4.3 or ARB_debug_output -- debug callback
    bool use_debug_groups            {false}; // GL 4.3 -- push/pop debug group (not in ARB_debug_output)

    // The device can source a vertex attribute from a 3-component 16-bit snorm
    // buffer (format_16_vec3_snorm). Vulkan guarantees
    // VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT for the 1/2/4-component 16-bit snorm
    // formats but NOT for VK_FORMAT_R16G16B16_SNORM, so the Vulkan backend
    // queries it per physical device; GL and Metal have it unconditionally.
    // A device without it must fall back to unquantized positions (or, later,
    // to a padded snorm16x4) - see doc/erhe/vertex_position_quantization.md.
    bool use_16_vec3_snorm_vertex_buffer{true};

    // The device can source a vertex attribute from a 3-component 16-bit unorm
    // buffer (format_16_vec3_unorm). Same Vulkan gap as the snorm sibling above:
    // VK_FORMAT_R16G16B16_UNORM is not in the mandatory vertex-buffer format
    // table. The optimized variant stores skinning weights in it (unorm16x3,
    // implicit sum); a device without it keeps the content format's unorm8x4
    // weights, which the shader reads through the passthrough encoding.
    bool use_16_vec3_unorm_vertex_buffer{true};

    // Same format, but as acceleration structure build input. Vulkan's mandatory
    // AS vertex format set includes VK_FORMAT_R16G16_SNORM and
    // VK_FORMAT_R16G16B16A16_SNORM but not the 3-component one, so the Vulkan
    // backend queries it per physical device. A device without it can still ray
    // trace quantized geometry through the 4-component format below.
    // Metal clears it: MTL::AttributeFormatShort3Normalized is 6 bytes and Metal
    // requires the vertex stride to be a multiple of the vertex format size,
    // which a padded stream-0 stride of 8 or 16 is not.
    bool use_16_vec3_snorm_acceleration_structure_vertex_buffer{true};

    // VK_FORMAT_R16G16B16A16_SNORM as acceleration structure build input. This one
    // IS in Vulkan's mandatory table. A quantized stream 0 is padded to an 8 or 16
    // byte stride, so the same buffer can be read as snorm16x4 in place (the build
    // uses xyz and ignores w) - which is how a quantized mesh reaches a BLAS on a
    // device that rejects the 3-component format, with no separate copy.
    bool use_16_vec4_snorm_acceleration_structure_vertex_buffer{true};

    // Smallest vertex stride an acceleration structure build accepts. Vulkan only
    // requires a multiple of the smallest component of the vertex format (2 bytes
    // here), so 1 is the right default; Metal's triangle geometry descriptor
    // documents a minimum of 12 bytes, which an unskinned quantized stream 0
    // (stride 8) does not reach. Mesh_memory declines quantization outright when
    // ray tracing is available and this exceeds the quantized stream-0 stride.
    std::size_t min_acceleration_structure_vertex_stride{1};

    // Backend minimums applied when a Vertex_stream is packed (see
    // erhe::dataformat::Vertex_stream_packing). 1 means no constraint, which is
    // what GL and Vulkan core impose; Metal requires a stride that is a multiple
    // of 4. Mesh_memory packs its formats with these before allocating anything.
    std::size_t min_vertex_attribute_alignment    {1};
    std::size_t min_vertex_stream_stride_alignment{1};

    // The SOLID_WIREFRAME standard-shader variant draws real polygon edges in
    // the lit fill fragment, which adds several flat varyings at high explicit
    // locations (v_bary / v_edge_mask / v_wire_color / v_wire_width at
    // locations 13..16). A backend clears this flag on devices that cannot
    // link the variant (historically the since-removed macOS OpenGL 4.1 path,
    // where the Apple GLSL 410 compiler failed to allocate the varyings:
    // "Implementation limit of 128 varying components exceeded ...
    // v_edge_mask"). Default true. When false the editor falls back to the
    // wide-line edge renderer instead of solid wireframe.
    bool use_solid_wireframe         {true};

    // Driver workarounds. Each flag marks a specific spec-valid construct that a
    // particular driver mishandles; it is detected at device init (usually by
    // driver ID) and drives both a WORKAROUND_* shader define (see
    // shader_stages_create_info.cpp) and matching C++ resource setup. We never
    // branch shaders on the graphics API itself - only on the concrete
    // capability/workaround. Policy: doc/erhe/shader_workarounds.md.
    //
    // Mesa KosmicKrisp (Vulkan-on-Metal) rejects OpImageRead from a storage
    // image (imageLoad on a `uniform image2D`) at vkCreateComputePipelines with
    // VK_ERROR_INVALID_SHADER_NV, even though the SPIR-V is valid and the same
    // driver accepts OpImageWrite. Shaders that need to read such an image must
    // instead sample it (texelFetch on a sampler2D); the bind group binds the
    // source as a combined_image_sampler. Emits WORKAROUND_NO_COMPUTE_STORAGE_IMAGE_READ.
    bool workaround_no_compute_storage_image_read{false};

    // AMD OpenGL driver on Windows (Radeon 890M, 32.0.32015.7029):
    // glGenerateTextureMipmap() on a texture view ignores the view's
    // TEXTURE_VIEW_MIN_LEVEL and builds the levels from level 0 of the
    // underlying storage, overwriting levels outside the view. C++ only (no
    // shader define): Blit_command_encoder::generate_mipmaps() builds a view's
    // chain with one blit per level and layer instead.
    bool workaround_view_mipmap_generation_ignores_view_min_level{false};

    // NVIDIA OpenGL driver (595.x, Linux): a one-iteration loop that indexes a
    // runtime-sized SSBO array at an index folding to a nonzero constant fails
    // to link with "C1068: array index out of bounds". Shaders get
    // "#pragma optionNV(unroll none)" (doc/erhe/shader_workarounds.md).
    bool workaround_unrolled_runtime_array_index_out_of_bounds{false};

    // NVIDIA OpenGL driver (620.x, Linux): two flat varyings sharing a location through component
    // qualifiers fail to link ("Type mismatch ... matched by location"). Emits
    // WORKAROUND_NO_VARYING_COMPONENT_ALIASING (doc/erhe/shader_workarounds.md).
    bool workaround_no_varying_component_aliasing{false};

    // NVIDIA Vulkan driver (595.x, Linux X11): with VkSwapchainPresentScalingCreateInfoKHR,
    // a present after the window resized fails internally ("Failed to initialize scaled
    // swapchain images (-2)"). C++ only: swapchains are created without present scaling.
    bool workaround_no_swapchain_present_scaling{false};

    // The flags below are C++ only too; doc/erhe/shader_workarounds.md
    // describes each limitation and the driver that has it.

    // NVIDIA OpenGL (https://developer.nvidia.com/bugs/6216668)
    bool workaround_debug_group_message_length_limit{false};

    // NVIDIA OpenGL (https://developer.nvidia.com/bugs/5799090)
    bool workaround_program_binding_lost_at_render_pass{false};

    // Intel OpenGL
    bool workaround_no_bindless_textures{false};

    // AMD Vulkan on Windows
    bool workaround_no_present_scaling_aspect_ratio_stretch{false};

    // AMD Vulkan on Windows, only while RenderDoc's capture layer is in use
    bool workaround_device_address_memory_faults_under_capture{false};

    // MoltenVK
    bool workaround_no_shader_draw_index{false};

    // limits
    int max_compute_workgroup_count[3] = { 1, 1, 1 };
    int max_compute_workgroup_size [3] = { 1, 1, 1 };
    int max_compute_work_group_invocations       {1};
    int max_compute_shared_memory_size           {1};
    int max_samples                              {0};
    int max_color_texture_samples                {0};
    int max_depth_texture_samples                {0};
    int max_framebuffer_samples                  {0};
    int max_integer_samples                      {0};
    int max_vertex_attribs                       {0};

    int max_texture_size                        {64};
    // Rasterizer sub-pixel precision in bits (Vulkan subPixelPrecisionBits,
    // GL_SUBPIXEL_BITS); 0 when the API does not report it (Metal). The
    // shadow caster vertex snap bound assumes at least 8
    // (doc/erhe/shadows.md "Tap offsets"); Shadow_renderer checks it.
    int sub_pixel_precision_bits                 {0};
    int max_3d_texture_size                      {0};
    int max_cube_map_texture_size                {0};
    int max_texture_buffer_size                  {0};
    int max_array_texture_layers                 {0};
    int max_sparse_texture_size                  {0};

    uint32_t max_per_stage_descriptor_samplers   {0};
    int max_combined_texture_image_units         {0};  // combined across all shader stages
    // Upper bound on any Texture_heap's max_textures: max_texture_heap_size
    // (texture_heap.hpp) bounded by the device's descriptor limits (Vulkan:
    // doc/erhe/vulkan_backend.md "Texture heap"). Equal to max_texture_heap_size where the heap
    // is not a descriptor array (OpenGL, Metal, null).
    uint32_t texture_heap_size                   {0};
    int max_uniform_block_size                   {0};
    int max_shader_storage_buffer_bindings       {0};
    int max_uniform_buffer_bindings              {0};
    int max_compute_shader_storage_blocks        {0};
    int max_compute_uniform_blocks               {0};
    int max_vertex_shader_storage_blocks         {0};
    int max_vertex_uniform_blocks                {0};
    int max_vertex_uniform_vectors               {0};
    int max_fragment_shader_storage_blocks       {0};
    int max_fragment_uniform_blocks              {0};
    int max_fragment_uniform_vectors             {0};
    int max_geometry_shader_storage_blocks       {0};
    int max_geometry_uniform_blocks              {0};
    int max_tess_control_shader_storage_blocks   {0};
    int max_tess_control_uniform_blocks          {0};
    int max_tess_evaluation_shader_storage_blocks{0};
    int max_tess_evaluation_uniform_blocks       {0};
    float max_texture_max_anisotropy{1.0f};

    std::vector<int> msaa_sample_counts;
    int max_depth_layers    {4};
    int max_depth_resolution{64};

    // Depth/stencil MSAA resolve capabilities. Bitmasks built from
    // Resolve_mode_flag_bit_mask values. Vulkan: filled from
    // VkPhysicalDeviceDepthStencilResolveProperties. Metal: hardcoded to the
    // OS-version-fixed support set. GL: sample_zero only.
    uint32_t supported_depth_resolve_modes      {Resolve_mode_flag_bit_mask::sample_zero};
    uint32_t supported_stencil_resolve_modes    {Resolve_mode_flag_bit_mask::sample_zero};
    bool     independent_depth_stencil_resolve  {false}; // arbitrary depth/stencil mode pairs allowed
    bool     independent_depth_stencil_resolve_none{false}; // either-but-not-both NONE allowed

    // implementation defined
    unsigned int shader_storage_buffer_offset_alignment{256};
    unsigned int uniform_buffer_offset_alignment       {256};
};

// Device-local (VRAM) memory budget snapshot. Vulkan fills this from VMA
// heap budgets (driver-accurate when VK_EXT_memory_budget is available,
// VMA's own estimate otherwise); other backends report zeros = unknown.
// Consumers holding large optional allocations (e.g. the lightmap baker
// working set) size them against get_remaining() instead of allocating
// blind and hitting VK_ERROR_OUT_OF_DEVICE_MEMORY.
class Memory_budget
{
public:
    uint64_t device_local_budget{0}; // bytes the process may use before oversubscribing; 0 = unknown
    uint64_t device_local_usage {0}; // bytes currently allocated by this process
    // What the backend's own allocator holds in device-local heaps (Vulkan:
    // VMA statistics over every allocator): memory blocks taken from the
    // driver, and the part of them handed out to buffers and images. The
    // difference is free space inside blocks; usage minus block bytes is
    // memory the driver reports outside the allocator (swapchain images,
    // driver internals). 0 = unknown.
    uint64_t device_local_block_bytes     {0};
    uint64_t device_local_allocation_bytes{0};

    [[nodiscard]] auto is_known     () const -> bool     { return device_local_budget > 0; }
    [[nodiscard]] auto get_remaining() const -> uint64_t { return (device_local_budget > device_local_usage) ? (device_local_budget - device_local_usage) : 0; }
};

// Device bookkeeping counters (Device::get_debug_state()): what a test
// isolation check compares between the start and the end of a test
// (doc/testing.md "GPU test isolation"). Read under the backend's own locks
// on demand; nothing is counted per frame for it. A counter a backend does not
// keep reads 0.
class Device_debug_state
{
public:
    // The frame end_frame() ends next; when none is open, the next frame to
    // be acquired.
    uint64_t    oldest_open_frame_id            {0};
    // Frames acquired and not ended.
    uint64_t    open_frame_count                {0};
    // Frames ended whose retirement (ring buffer ranges, completion
    // handlers) has not run.
    uint64_t    unretired_frame_count           {0};
    // Committed command buffers whose completion has not been seen (Metal,
    // Metal 4; the other backends retire by frame).
    std::size_t uncompleted_command_buffer_count{0};
    // Completion handlers (deferred releases) queued and not run.
    std::size_t completion_handler_count        {0};
    // Ring buffers in the pool; the busy ones hold unretired ranges or
    // pending readbacks, and bytes_in_use is the span between their read
    // and write positions.
    std::size_t ring_buffer_count               {0};
    std::size_t busy_ring_buffer_count          {0};
    std::size_t ring_buffer_bytes_in_use        {0};
    // Sum of the pool's ring buffer capacities (the memory the pool holds).
    std::size_t ring_buffer_capacity_bytes      {0};
};

using Shader_error_callback   = std::function<void(const std::string& error_log, const std::string& shader_source, const std::string& callstack)>;
using Device_message_callback = std::function<void(Message_severity severity, const std::string& message, const std::string& callstack)>;
using State_dump_callback     = std::function<void(const std::string& state_dump)>;

// One stage of a built program: the SPIR-V module the device uses (optimized
// when Graphics_config::spirv_optimization is on).
class Shader_program_module
{
public:
    Shader_type                    type{Shader_type::vertex_shader};
    std::span<const unsigned int>  spirv;
    std::string_view               cache_key{}; // the Spirv_cache entry; empty when the module is not cached
};
// Called on the building thread for every program built from SPIR-V, compiled or
// served from the Spirv_cache.
using Shader_program_observer = std::function<void(const Shader_stages_create_info& create_info, std::span<const Shader_program_module> modules)>;
using Trace_callback          = std::function<void(const std::string& message)>;

class Frame_state;
class Frame_begin_info;
class Frame_end_info;

// Outcome of a submit the caller waited for.
enum class Submit_status : unsigned int {
    completed,
    failed     // the GPU did not run the command buffer to its end (logged); what it was to write is undefined
};

// While alive, the shader errors this thread reports to the device are collected
// here instead of reaching the shader error callback (doc/erhe/graphics.md "Shader errors").
class Shader_error_capture final
{
public:
    explicit Shader_error_capture(Device& device);
    ~Shader_error_capture() noexcept;
    Shader_error_capture(const Shader_error_capture&) = delete;
    void operator=      (const Shader_error_capture&) = delete;

    [[nodiscard]] auto get_errors() const -> const std::string&;

private:
    friend class Device;
    Device&               m_device;
    Shader_error_capture* m_previous{nullptr};
    std::string           m_errors;
};

// Thrown by the constructor of Device when the graphics device can not be used; the reasons are also in the log
// (doc/erhe/graphics.md "Device refusal").
class Device_refused : public std::runtime_error
{
public:
    explicit Device_refused(std::vector<std::string> reasons);

    [[nodiscard]] auto get_reasons() const -> const std::vector<std::string>&;

private:
    std::vector<std::string> m_reasons;
};

class Device_impl;
class Device final
{
public:
    // Throws Device_refused.
    Device(
        const Surface_create_info&      surface_create_info,
        const Graphics_config&          graphics_config,
        Device_message_callback         device_message_callback  = {},
        const Vulkan_external_creators* vulkan_external_creators = nullptr
    );
    Device         (const Device&) = delete;
    void operator= (const Device&) = delete;
    Device         (Device&&)      = delete;
    void operator= (Device&&)      = delete;
    ~Device() noexcept;

    // Device-frame lifecycle. A frame is bracketed by wait_frame() at the
    // top and end_frame() at the bottom, with one or more cb submits in
    // between. All cbs are obtained from get_command_buffer() and
    // committed via submit_command_buffers(). See doc/erhe/graphics.md
    // ("Frame lifecycle") for the full sequence.
    //
    // Up to get_number_of_frames_in_flight() frames may be open at once
    // (frame F+1 acquired while F is still recording, possibly on another
    // thread). Frames are acquired and ended strictly in id order; frame F
    // uses the frame-in-flight slot F % get_number_of_frames_in_flight().
    //
    //   wait_for_frame_start
    //               -- the pacing half of the frame start: advance the
    //                  started-frame counter and return the id of the
    //                  frame it starts, open that frame's time record
    //                  (CPU slot begin), refresh the GPU clock
    //                  calibration and harvest GPU frame brackets. Reads
    //                  no state end_frame() writes, so it may run while
    //                  another thread is still between the previous
    //                  frame's submits and end_frame() (the editor's M1).
    //   acquire_frame_slot(frame_id)
    //               -- the resource half: verify frame_id is the frame
    //                  after the newest acquired one and that at most
    //                  get_number_of_frames_in_flight() frames are then
    //                  open, pace the slot on the device's timeline
    //                  semaphore (wait for frame_id - N to retire) and
    //                  recycle the per-(frame_in_flight, thread_slot)
    //                  command pools of that slot. Frame frame_id is open
    //                  from here until its end_frame().
    //   wait_frame  -- wait_for_frame_start() then acquire_frame_slot(),
    //                  for callers that run the whole frame on one thread.
    //   begin_frame -- (legacy single-cb shim) open the oldest open
    //                  frame's legacy command buffer for recording. New
    //                  code should not call this; record into the cb
    //                  returned from get_command_buffer() instead.
    //   end_frame(frame_id)
    //               -- END THE OLDEST OPEN FRAME. THAT IS ALL.
    //                  Verifies frame_id is the oldest open frame.
    //                  Does NOT submit any command buffer.
    //                  Does NOT present any swapchain image.
    //                  Submission and presentation belong to
    //                  submit_command_buffers (which presents
    //                  implicitly when a cb engaged a swapchain via
    //                  Command_buffer::begin_swapchain). end_frame
    //                  signals the device timeline at frame_id; the
    //                  acquire_frame_slot() of frame_id + N consumes
    //                  that timeline value to unblock pool reset.
    //   end_frame() -- end_frame(oldest open frame), for callers that
    //                  run the whole frame on one thread.
    [[nodiscard]] auto wait_for_frame_start() -> uint64_t;
    [[nodiscard]] auto acquire_frame_slot  (uint64_t frame_id) -> bool;
    [[nodiscard]] auto wait_frame          () -> bool;

    [[nodiscard]] auto begin_frame() -> bool;
    [[nodiscard]] auto end_frame  () -> bool;
    [[nodiscard]] auto end_frame  (uint64_t frame_id) -> bool;

    // Legacy compat overloads. Frame_begin_info / Frame_end_info are
    // ignored (presentation moved to submit_command_buffers). Kept only
    // so existing call sites compile while migrating.
    [[nodiscard]] auto begin_frame(const Frame_begin_info& frame_begin_info) -> bool;
    [[nodiscard]] auto end_frame  (const Frame_end_info& frame_end_info) -> bool;

    // Blocks until all in-flight device frames complete; flushes pending
    // completion handlers. For init boundaries, not the steady-state loop.
    void wait_idle();

    // Fragment shader invocations per pipeline bind range of the next frame
    // whose command buffers begin after the call (doc/plans/shader_cost.md A1).
    // false: unsupported (Device_info::pipeline_statistics_query) or a capture
    // is in flight. take_ returns the capture once that frame has completed.
    [[nodiscard]] auto request_fragment_invocation_capture() -> bool;
    [[nodiscard]] auto take_fragment_invocation_capture   () -> std::optional<Fragment_invocation_capture>;

    // Drop every cached graphics pipeline that was built against any
    // previously-compiled shader stages. Backends that key their pipeline
    // cache on raw shader-module handles (Vulkan) MUST flush the cache
    // when those shader stages are destroyed -- otherwise drivers that
    // recycle module handle values cause stale pipelines to be returned
    // for fresh modules. Backends without that hazard (OpenGL, Metal,
    // Null) implement this as a no-op. Pipelines are destroyed via the
    // backend's deferred-destruction queue so in-flight GPU work stays
    // valid.
    void clear_render_pipeline_cache();

    // Observers of Base_render_pipeline variant creation and destruction. Any
    // thread; not from inside an observer call. remove returns after the calls
    // already running on other threads have finished.
    void add_render_pipeline_observer   (IRender_pipeline_observer& observer);
    void remove_render_pipeline_observer(IRender_pipeline_observer& observer);

    // Init-time prewarm. Constructs a Render_pipeline from the supplied
    // create_info and discards it; on Vulkan the resulting binary is
    // retained in the driver-level VkPipelineCache (m_pipeline_cache,
    // persisted across runs - vulkan_pipeline_cache_file.hpp) because
    // Render_pipeline_impl's constructor calls vkCreateGraphicsPipelines
    // with that cache. Subsequent constructions
    // (or set_render_pipeline_state cache misses) with the same shader
    // modules + pipeline-state tuple skip the IR-optimization step and
    // complete significantly faster -- this is the dominant cost in the
    // first-frame budget on tile-based mobile drivers (Adreno on Quest).
    //
    // Note: this populates the driver-level binary cache only. The
    // application-level VkPipeline cache that Render_command_encoder_impl
    // populates (keyed on the active VkRenderPass pointer) is NOT
    // populated by this call -- a runtime bind still calls
    // vkCreateGraphicsPipelines once, but reuses the warmed driver cache.
    // OpenGL and Null backends are effectively no-ops, as is Metal 3 (no
    // persisted binary archive); on Metal 4 the pipeline lands in the
    // pipeline archive written at device destruction
    // (metal4_pipeline_compiler.hpp).
    //
    // Caller contract: create_info must be well-formed (non-null
    // shader_stages with valid modules, formats matching a render pass
    // the runtime will use). Malformed create_infos surface as
    // Message_severity::error from the backend, which the editor wires
    // to ERHE_FATAL when validation layers are on -- prewarm is not a
    // place to probe with speculative inputs.
    void warmup_render_pipeline(const Render_pipeline_create_info& create_info);

    // Tear down and rebuild the platform surface and its swapchain. Used
    // on Android when the activity returns from background with a new
    // ANativeWindow: the existing VkSurfaceKHR is destroyed, a fresh one
    // is created over the Context_window's current native window, and a
    // new Swapchain is constructed (its actual VkSwapchainKHR is
    // initialised lazily on the next wait_frame/init_swapchain pass).
    // No-op + returns false if there is no surface today or if any step
    // fails. Caller is expected to be in idle device-frame state.
    [[nodiscard]] auto recreate_surface_for_new_window() -> bool;

    [[nodiscard]] auto is_in_swapchain_frame() const -> bool;

    void start_frame_capture       ();
    void end_frame_capture         ();

    // Allocate a fresh Command_buffer from the pool owned by
    // (frame-in-flight slot of get_frame_index(), thread_slot); that frame
    // must be open (acquired and not ended), and the cb carries its id
    // (Command_buffer::get_frame_id()). The returned cb is
    // in the initial state; the caller must call begin() before
    // recording. Lifetime is owned by the per-(frame_in_flight,
    // thread_slot) pool inside the backend Device_impl: the cb stays
    // valid until the next time the frame-in-flight slot completes a
    // GPU submit, at which point the pool is reset wholesale.
    [[nodiscard]] auto get_command_buffer(unsigned int thread_slot) -> Command_buffer&;

    // Submit a list of recorded Command_buffers to the graphics queue.
    // For each cb the backend collects the wait/signal semaphores and
    // CPU-side fence waits registered via Command_buffer::wait_for_*
    // / signal_*, splices them into a single VkSubmitInfo2 (Vulkan)
    // or equivalent, then submits.
    //
    // Implicit present: if any cb engaged a swapchain via
    // Command_buffer::begin_swapchain, the swapchain's per-slot
    // present semaphore is signalled by this submit and
    // vkQueuePresentKHR / swap_buffers / presentDrawable is driven
    // automatically right after the submit returns. Callers do not
    // need a separate present step.
    void submit_command_buffers    (std::span<Command_buffer* const> command_buffers);

    // Submit one recorded Command_buffer and block until its GPU work
    // completes. Narrow synchronous helper for load-time upload flushing:
    // unlike wait_idle() it fires no completion handlers and touches no
    // frame state, so it is safe to call in the middle of a frame while
    // the frame's own command buffer is still recording. Vulkan waits on
    // the cb's implicit fence; other backends fall back to a full device
    // wait after the submit. A caller that reads the results back checks the status.
    [[nodiscard]] auto submit_command_buffer_and_wait(Command_buffer& command_buffer) -> Submit_status;

    void add_completion_handler    (std::function<void()> callback);
    void on_thread_enter           ();

    // True when a worker thread may perform GPU work: unconditionally on
    // backends with no per-thread context concept (Vulkan, Metal, null);
    // on GL, when the worker share-context pool exists (it does not when
    // the device has no window to share from). GPU-touching worker call
    // sites branch on this and take their main-thread fallback when false;
    // see gl-worker-thread-contexts.md, "Pool, creation and lifetime".
    [[nodiscard]] auto supports_worker_contexts() const -> bool;

    // Reads the most recently composited frame back to host memory as tightly
    // packed 8-bit RGBA (out_format = format_8_vec4_srgb). Returns false if the
    // backend / configuration does not support it (Vulkan and Metal). Headless
    // (emulated swapchain): synchronous readback. Windowed (real WSI
    // swapchain): collects a capture previously armed with
    // request_frame_capture() once a frame has recorded it - arm, render a
    // frame, then call this. Intended for infrequent diagnostic capture
    // (e.g. MCP screenshots), not the hot path.
    [[nodiscard]] auto capture_last_frame(
        int&                      out_width,
        int&                      out_height,
        erhe::dataformat::Format& out_format,
        std::vector<std::byte>&   out_pixels
    ) -> bool;

    // Arms a one-shot capture of the next composited frame on the real WSI
    // swapchain; the copy is recorded by that frame's swapchain render pass
    // and collected with capture_last_frame() afterwards. Returns false when
    // no capture path exists (null backend, no surface, or the surface
    // does not support reading its images back); returns true and is a no-op
    // when headless (capture_last_frame is already synchronous there).
    [[nodiscard]] auto request_frame_capture() -> bool;

    [[nodiscard]] auto get_surface                        () -> Surface*;
    // Presentation pre-rotation the renderer must apply to its final swapchain
    // pass (Android landscape on a portrait-native panel). identity elsewhere.
    [[nodiscard]] auto get_surface_transform              () -> Surface_transform;
    // How the final pass writes the window swapchain; hardware_srgb without a surface.
    [[nodiscard]] auto get_surface_output_transfer        () -> Output_transfer;
    // The window swapchain's color format; format_undefined without a surface.
    [[nodiscard]] auto get_surface_color_format           () -> erhe::dataformat::Format;
    [[nodiscard]] auto get_handle                         (const Texture& texture, const Sampler& sampler) const -> uint64_t;
    // Creates a tiny 2x2 fallback texture, populated with a debug
    // pattern. The pixel upload is recorded into init_command_buffer;
    // the caller must end + submit it (and wait on the GPU) before
    // the returned texture is sampled.
    [[nodiscard]] auto create_dummy_texture               (Command_buffer& init_command_buffer, erhe::dataformat::Format format) -> std::shared_ptr<Texture>;
    [[nodiscard]] auto get_buffer_alignment               (Buffer_target target) -> std::size_t;
    // The device frame of the CALLING ROLE (erhe::utility::Thread_roles).
    // The render role (a dedicated render thread) gets the oldest open
    // frame, the one its end_frame() ends. Every other caller - the main
    // thread, worker threads, and programs that never set the roles - gets
    // the newest acquired frame while it is open, otherwise the next frame
    // to be acquired. With at most one frame open the two are the same
    // frame. Ring-buffer entries, completion handlers, deferred
    // destruction and command buffers are keyed on this id, so each role
    // touches only the frame it records: the main thread the frame it
    // prepares, the render thread the frame it renders.
    [[nodiscard]] auto get_frame_index                    () const -> uint64_t;

    // How many device frames the backend keeps in flight. Sizes anything that
    // must hold one copy per unretired frame.
    [[nodiscard]] auto get_number_of_frames_in_flight     () const -> std::size_t;

    // True when the GPU has fully retired all work submitted for the given
    // frame index -- memory last read by that frame can be written again, and
    // resources it referenced can be destroyed. Every backend answers this
    // CONSERVATIVELY: a frame that is in fact complete may still be reported
    // incomplete (costing a deferral), never the reverse (which would corrupt
    // a frame still reading).
    [[nodiscard]] auto is_frame_completed                 (uint64_t frame) const -> bool;

    [[nodiscard]] auto allocate_ring_buffer_entry         (Buffer_target buffer_target, Ring_buffer_usage usage, std::size_t byte_count) -> Ring_buffer_range;

    // Host-visible staging for uploads that may wait a frame, with a hard
    // cap of capacity_byte_count bytes in flight: one CPU_write ring of that
    // size that never spills. Returns an EMPTY range when there is no room
    // now; the caller retries next frame, once frame completion retired
    // older ranges. A request larger than the cap gets a one-shot buffer,
    // only while nothing else is staged, so it still makes progress. The
    // capacity is a parameter of the request (callers pass their setting);
    // a different value replaces the ring once it is idle. Main thread role
    // only. See doc/erhe/ring_buffer_memory.md "Upload staging cap".
    [[nodiscard]] auto allocate_upload_staging            (Buffer_target buffer_target, std::size_t byte_count, std::size_t capacity_byte_count) -> Ring_buffer_range;
    [[nodiscard]] auto get_upload_staging_usage           () const -> Upload_staging_usage;
    [[nodiscard]] auto make_blit_command_encoder          (Command_buffer& command_buffer) -> Blit_command_encoder;
    [[nodiscard]] auto make_compute_command_encoder       (Command_buffer& command_buffer) -> Compute_command_encoder;
    [[nodiscard]] auto make_render_command_encoder        (Command_buffer& command_buffer) -> Render_command_encoder;
    [[nodiscard]] auto create_render_pipeline             (const Render_pipeline_create_info& create_info) -> std::unique_ptr<Render_pipeline>;
    [[nodiscard]] auto get_format_properties              (erhe::dataformat::Format format) const -> Format_properties;

    // Probe whether a 2D VK_IMAGE_TILING_OPTIMAL image of the given format with
    // the supplied Image_usage_flag_bit_mask combination can actually be
    // created on this device. On Vulkan this calls
    // vkGetPhysicalDeviceImageFormatProperties2; on OpenGL it asks the driver
    // for the format and its use as an attachment. Intended
    // for diagnosing XR swapchain usage-mask issues where the runtime may
    // allocate images with more usage bits than the app requests.
    [[nodiscard]] auto probe_image_format_support         (erhe::dataformat::Format format, uint64_t usage_mask) const -> bool;

    // The depth / stencil formats usable as an attachment (depth- or
    // stencil-renderable), not every format the device can sample.
    [[nodiscard]] auto get_supported_depth_stencil_formats() const -> std::vector<erhe::dataformat::Format>;
                  void sort_depth_stencil_formats         (std::vector<erhe::dataformat::Format>& formats, unsigned int sort_flags, int requested_sample_count) const;
    [[nodiscard]] auto choose_depth_stencil_format        (const std::vector<erhe::dataformat::Format>& formats) const -> erhe::dataformat::Format;
    [[nodiscard]] auto choose_depth_stencil_format        (unsigned int sort_flags, int requested_sample_count) const -> erhe::dataformat::Format;
    [[nodiscard]] auto get_shader_monitor                 () -> Shader_monitor&;
    [[nodiscard]] auto get_info                           () const -> const Device_info&;
    [[nodiscard]] auto get_graphics_config                () const -> const Graphics_config&;

    // Current device-local memory budget/usage (see Memory_budget). Cheap
    // to call every frame; values refresh as allocations come and go.
    [[nodiscard]] auto get_memory_budget                  () const -> Memory_budget;

    // Bookkeeping counters (Device_debug_state). For test isolation checks
    // and diagnostics, not the steady-state loop: takes the backend's frame
    // and completion locks.
    [[nodiscard]] auto get_debug_state                    () const -> Device_debug_state;

    // The single source of truth for the reverse-Z choice. Returns true when
    // reverse-Z (near=1.0, far=0.0) should be used: the API must natively
    // support it (native_depth_range == zero_to_one -- Vulkan/Metal always,
    // OpenGL only with glClipControl) AND the user must not have set
    // Graphics_config::force_disable_reverse_depth. The value is fixed for the
    // lifetime of the device; every reverse-depth-dependent decision (pipeline
    // depth compare op, depth clear value, projection matrices, shadow
    // comparison samplers, clip_depth_direction) must derive from this query
    // rather than caching its own copy.
    [[nodiscard]] auto get_reverse_depth                  () const -> bool;
    [[nodiscard]] auto get_impl                           () -> Device_impl&;
    [[nodiscard]] auto get_impl                           () const -> const Device_impl&;
#if defined(ERHE_SPIRV)
    [[nodiscard]] auto get_spirv_cache                    () -> Spirv_cache&;
    // The shader variant browser recorder, or null when
    // Graphics_config::shader_variant_browser_directory is empty.
    [[nodiscard]] auto get_shader_variant_report          () -> Shader_variant_report*;
    void               set_shader_program_observer        (Shader_program_observer observer);
    void               notify_shader_program              (const Shader_stages_create_info& create_info, std::span<const Shader_program_module> modules);
#endif
    [[nodiscard]] auto get_shader_source_cache            () -> Shader_source_cache&;
    // Shader and pipeline build counts and times since device creation. Thread-safe.
    [[nodiscard]] auto get_build_statistics               () const -> Build_statistics;
    [[nodiscard]] auto get_build_statistics_accumulator   () -> Build_statistics_accumulator&;
    void               set_shader_error_callback          (Shader_error_callback callback);
    void               set_state_dump_callback            (State_dump_callback callback);
    void               set_trace_callback                 (Trace_callback callback);
    void               shader_error                       (const std::string& error_log, const std::string& shader_source);
    void               device_message                     (Message_severity severity, const std::string& message);
    void               state_dump                         (const std::string& dump);
    void               trace                              (const std::string& message);

    // Frame time records (frame pacing step P0.2): per-frame event
    // timestamps for the frame pacer and profiling tools, backend-neutral
    // storage filled by the backend and read by the app (observer mode,
    // step P2.1). Thread-safe (the recorder locks every access).
    [[nodiscard]] auto get_frame_time_recorder            () -> erhe::frame_pacing::Frame_time_recorder&;
    // Display refresh period (seconds) of the display the window is on; 0.0
    // while unknown. Resolved by the Display_refresh_resolver from the
    // window's display mode, the swapchain timing query and the init
    // calibration (display_refresh_resolver.hpp); the resolver applies its
    // decision here, backends and the window feed the resolver.
    void               set_display_refresh_duration_seconds(double seconds);
    [[nodiscard]] auto get_display_refresh_duration_seconds() const -> double;
    [[nodiscard]] auto get_display_refresh_resolver         () -> Display_refresh_resolver&;
    [[nodiscard]] auto get_display_refresh_report           () const -> Display_refresh_report;
    // True while the resolver's init calibration measures the display's
    // own cadence. The frame pacing actuators (release gate, present-request
    // holdback, present-wait clamp) stay idle meanwhile: a cadence they
    // imposed would be read back as the display's, and the clamp's
    // vkWaitForPresentKHR from another thread would race the calibration's
    // on the swapchain (externally synchronized).
    [[nodiscard]] auto is_display_refresh_calibrating       () const -> bool;
    // Present-wait clamp (frame pacing FR5, implementation plan step P2.2):
    // block until the frame with the given device frame index has been
    // displayed, bounded by timeout_ns. Safe to call speculatively: returns
    // unsupported (immediately) when no present-wait path exists.
    [[nodiscard]] auto wait_for_displayed_frame             (std::int64_t frame_id, uint64_t timeout_ns) -> Present_wait_result;
    // Target present time (frame pacing FR3, implementation plan step P2.3):
    // request that the given frame's present is displayed at target_time
    // (reference-clock seconds, the Frame_time_recorder clock). Consumed by
    // the backend at the frame's vkQueuePresentKHR; ignored when present
    // timing is unavailable or the frame id does not match the presented
    // frame. 0.0 clears the request. hold_until_seconds is the pacer's
    // present-request holdback deadline (claim C15 mitigation): the backend
    // delays vkQueuePresentKHR until this reference-clock time. Computed by
    // the pacer from the TRACKED grid (deviation 12: the queried
    // refreshDuration can be grossly wrong); 0.0 = no holdback. Called by
    // the thread that submits the frame (the present path reads it there).
    void               set_present_target_time              (std::int64_t frame_id, double target_time_seconds, double hold_until_seconds = 0.0);
    // GPU pre-warm of one frame (claim C26, Present_calibration::prewarm_seconds):
    // the backend runs this much extra GPU work after the frame's work,
    // ordered after it (Metal tier M); 0.0 = none. Called by the thread that
    // submits the frame, which also reads it there.
    void               set_present_prewarm                  (std::int64_t frame_id, double seconds);
    [[nodiscard]] auto get_present_prewarm                  (std::int64_t frame_id) const -> double;
    // Resolved frame pacing tier (doc/frame_pacing/capability_tiers.md,
    // implementation plan P4.2). Resolved once at device init from the
    // capability probes and the frame_pacing_tier graphics config; the
    // resolved tier owns the swapchain present mode and image count (tier W
    // wants fifo_latest_ready + present timing, tier S wants plain FIFO +
    // minimum image count for backpressure), so it cannot change without a
    // swapchain-owning restart.
    [[nodiscard]] auto get_frame_pacing_tier                () const -> Frame_pacing_tier;
    // True when the presentation path displays an image at the first refresh
    // at or after its target present time and takes it when its GPU work
    // ends (Metal tier M, measured on the macOS compositor): a frame then
    // displayed after its target is evidence of the presentation deadline,
    // so the frame pacer may estimate its deadline offset
    // (erhe::frame_pacing::Deadline_offset_source::estimated). False where
    // targets are ignored or unverified (the Vulkan tier W holdback path).
    [[nodiscard]] auto is_present_target_time_honored       () const -> bool;
    // Present calibration (present_calibration.hpp): measured at device
    // init by a backend whose presentation path honors target present times
    // (Metal tier M, Vulkan VK_GOOGLE_display_timing), or adopted from the
    // present calibration cache (present_calibration_cache.hpp,
    // doc/erhe/graphics.md "Present calibration cache"); not done elsewhere.
    // A display change re-reads it from the cache or clears it
    // (refresh_present_calibration_for_display). Thread-safe; the getters
    // return copies.
    [[nodiscard]] auto get_present_calibration              () const -> Present_calibration;
    [[nodiscard]] auto get_present_calibration_state        () const -> Present_calibration_state;
    // Allocation-free summary (source, measurement time, cache file) for
    // per-frame UI.
    void               get_present_calibration_summary      (Present_calibration_summary& out) const;
    // The request offset of a valid calibration (seconds before the target
    // vsync); nullopt: the backend's default. Read by the thread that
    // presents.
    [[nodiscard]] auto get_present_request_offset           () const -> std::optional<double>;
    // Backend, device init: the calibration's cache key for the window's
    // display and the backend's GPU and present path; on a cache hit the
    // entry is adopted into in_out (its prewarm rate kept) and true is
    // returned, so the backend skips the probes.
    [[nodiscard]] auto begin_present_calibration            (erhe::window::Context_window* window, std::string_view gpu_name, Present_path present_path, Present_calibration& in_out) -> bool;
    // Backend, device init: the probes' result; written to the cache when
    // valid.
    void               finish_present_calibration           (const Present_calibration& result);
    // Backend, on the window's display-changed callback (main thread): the
    // key is recomputed; a changed key adopts the cached entry for it or
    // clears the calibration. True when the calibration changed (the caller
    // then re-applies the presentation, Display_refresh_resolver).
    [[nodiscard]] auto refresh_present_calibration_for_display() -> bool;
    // Deletes the current key's cache entry, so the next start measures:
    // stale evidence (the deadline estimate stuck at its ceiling) or an
    // explicit re-measure (MCP recalibrate_present, Settings window). The
    // running session keeps its calibration. Returns the deleted file name,
    // empty when there was none.
    auto               remove_present_calibration_cache_entry(std::string_view reason) -> std::string;

    // Returns the underlying GPU and OS-platform handles needed to populate
    // XrGraphicsBinding*KHR structs. Backend-neutral: Vulkan backend fills
    // vk_*, OpenGL backend fills gl_* (HDC/HGLRC on Win32, wl_display on
    // Wayland), other backends return zero-initialized.
    [[nodiscard]] auto get_native_handles                 () const -> Native_device_handles;

private:
    [[nodiscard]] auto make_display_refresh_resolver(const Graphics_config& graphics_config) -> std::unique_ptr<Display_refresh_resolver>;

#if defined(ERHE_SPIRV)
    // One glslang::InitializeProcess() reference per device; glslang counts them under its own mutex.
    class Glslang_process
    {
    public:
        Glslang_process();
        ~Glslang_process() noexcept;
        Glslang_process(const Glslang_process&) = delete;
        void operator=(const Glslang_process&) = delete;
    };
    // First member: initialized before and finalized after every compile of m_impl.
    Glslang_process              m_glslang_process;
#endif
    Device_message_callback      m_device_message_callback{};
    // Owned through unique_ptr so this header forward-declares their
    // types: Frame_time_recorder brings <chrono>, the caches <filesystem>
    // and <map>, into every translation unit that includes device.hpp.
    // Declared before m_impl, which builds shaders and pipelines.
    Build_statistics_accumulator m_build_statistics;

    // Declared before m_impl: its pipelines notify on destruction.
    friend class Base_render_pipeline;
    void notify_render_pipeline_created       (Base_render_pipeline& base, const Render_pipeline_create_info& create_info);
    void notify_base_render_pipeline_destroyed(Base_render_pipeline& base);
    [[nodiscard]] auto begin_render_pipeline_notification() -> std::vector<IRender_pipeline_observer*>;
    void end_render_pipeline_notification();

    std::mutex                              m_render_pipeline_observer_mutex;
    std::condition_variable                 m_render_pipeline_notification_done;
    std::vector<IRender_pipeline_observer*> m_render_pipeline_observers;
    std::size_t                             m_render_pipeline_notification_count{0};
    // Declared before m_impl: the backend's init feeds the resolver (the
    // window's display mode) and the resolver applies to the recorder.
    std::unique_ptr<erhe::frame_pacing::Frame_time_recorder> m_frame_time_recorder;
    std::unique_ptr<Display_refresh_resolver>                 m_display_refresh_resolver;
    std::unique_ptr<Present_calibration_store>                m_present_calibration_store;
    std::int64_t                 m_present_prewarm_frame_id{-1};
    double                       m_present_prewarm_seconds {0.0};
    std::unique_ptr<Device_impl> m_impl;
    // Started-frame counter (wait_for_frame_start); touched only by the
    // thread that starts frames, never by end_frame().
    uint64_t                     m_next_frame_start_id{0};
    bool                         m_frame_start_pending{false};
#if defined(ERHE_SPIRV)
    std::unique_ptr<Spirv_cache> m_spirv_cache;
    std::unique_ptr<Shader_variant_report> m_shader_variant_report;
    std::mutex                   m_shader_program_observer_mutex;
    Shader_program_observer      m_shader_program_observer{};
#endif
    std::unique_ptr<Shader_source_cache> m_shader_source_cache;
    Shader_error_callback        m_shader_error_callback  {};
    State_dump_callback          m_state_dump_callback    {};
    Trace_callback               m_trace_callback         {};
};

[[nodiscard]] auto get_depth_function(Compare_operation depth_function, bool reverse_depth = true) -> Compare_operation;


} // namespace erhe::graphics
