#pragma once

#include "erhe_graphics/device.hpp"
#include "erhe_graphics/shader_resource.hpp"
#include "erhe_graphics/ring_buffer_client.hpp"
#include "erhe_graphics/ring_buffer_range.hpp"
#include "erhe_graphics/sampler.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/light_frustum_fit.hpp"
#include "erhe_math/aabb.hpp"
#include "erhe_math/viewport.hpp"
#include "erhe_scene_renderer/caster_extents_identity.hpp"
#include "erhe_scene_renderer/light_cluster.hpp"
#include "erhe_scene_renderer/light_cluster_gpu_binner.hpp"
#include "erhe_scene_renderer/shader_key.hpp"
#include "erhe_scene_renderer/light_set.hpp"

#include <memory>

namespace erhe::graphics {
    class Render_command_encoder;
    class Texture;
    class Texture_heap;
}
namespace erhe::primitive {
    class Material;
}

namespace erhe::scene_renderer {

class Shadow_renderer;

// The light records (doc/erhe/scene_renderer.md "Light records"), split by
// what the fragment light loops read (hot) and what only the caster pass and
// the debug views read (cold). All members are vec4 / mat4, so the std430
// layouts carry no padding.
//
// Shading record of every shaded light (light_array_block, GLSL struct Light,
// 48 bytes, indexed by slot): the unshadowed loops and the ray-hit loops.
class Light_struct
{
public:
    std::size_t position_and_inner_spot_cos;    // vec4 (vec3, float)
    std::size_t direction_and_outer_spot_cos;   // vec4 (vec3, float)
    std::size_t radiance_and_range;             // vec4 (intensity * color, range)
};

// Hot record of a shadow-mapped light (light_shadowed_array_block, GLSL
// struct Light_shadowed, 224 bytes): the shading fields and everything the
// fragment's shadow lookup reads, so a shadow-mapped light's loop iteration
// reads one contiguous record. Indexed by shadow record index: 2D shadow map
// layer i for i < Light_projections::shadow_map_2d_slots.size(), else point
// shadow cube i - shadow_map_2d_slots.size(); the slot ordering (type major,
// shadow-mapped prefix per type) makes it the slot less the unshadowed slots
// before it (erhe_light_shadow_record() in erhe_light_record.glsl,
// get_shadow_record_index()).
class Light_shadowed_struct
{
public:
    std::size_t position_and_inner_spot_cos;    // vec4, as Light_struct
    std::size_t direction_and_outer_spot_cos;   // vec4, as Light_struct
    std::size_t radiance_and_range;             // vec4, as Light_struct
    // The light camera position (world_from_light_camera[3]; the light
    // position for spot and point lights), the view origin of this light's
    // shadow passes; w: the raster vertex depth bound
    // (Light_shadow_limits::raster_vertex_depth, doc/erhe/shadows.md
    // "Minimum bias").
    std::size_t view_origin;                    // vec4 (xyz, raster vertex depth bound)
    // x: the caster vertex rounding bound (Light_shadow_limits::
    // caster_vertex_rounding, world units); y: the 2D shadow map array layer;
    // z: the point shadow cube index; w: 1 when the distance technique's ray
    // spread condition holds (Light_shadow_limits::distance_rays_valid), else
    // 0. The layer and cube are small integers, exact in float, and the
    // shader samples with them as floats.
    std::size_t shadow_params;                  // vec4 (caster vertex rounding, layer, cube, distance rays valid)
    // The light's view-relative matrices (doc/erhe/shadows.md "View-relative
    // positions"): texture_from_world and its inverse with the world
    // translated so that view_origin is at the origin, composed in double
    // (get_clip_from_view_relative()); the caster passes and the receiver read
    // the same bits. Identity for point lights, which read none of them.
    std::size_t texture_from_view_relative;     // mat4
    std::size_t view_relative_from_texture;     // mat4
    // The normal-offset lookup's per-light constants (Shadow_bias_mode::
    // normal_offset, doc/erhe/shadows.md "Normal offset bias"): x the world
    // size of one shadow texel at unit depth (the texel size for a
    // directional light; times the light distance for a perspective one),
    // y 1 for a perspective light (spot, point), 0 for a directional light.
    std::size_t mobile_bias;                    // vec4 (texel size at unit depth, perspective, 0, 0)
};

// Cold record of a shadow-mapped light (light_shadow_world_array_block, GLSL
// struct Light_shadow_world, 128 bytes, indexed like Light_shadowed): the
// world-space shadow transforms only the shadow debug views read (shader
// debug shadowmap_texels, shadow_debug.vert).
class Light_shadow_world_struct
{
public:
    std::size_t texture_from_world;             // mat4
    std::size_t world_from_texture;             // mat4
};

class Light_block
{
public:
    std::size_t  shadow_texture_compare;       // uvec2
    std::size_t  shadow_texture_no_compare;    // uvec2

    std::size_t  directional_light_count;      // uint
    std::size_t  spot_light_count;             // uint
    std::size_t  point_light_count;            // uint
    std::size_t  directional_shadow_count;     // uint - shadow-mapped prefix size for directional lights

    std::size_t  spot_shadow_count;            // uint - shadow-mapped prefix size for spot lights
    std::size_t  point_shadow_count;           // uint - shadow-mapped prefix size for point lights
    std::size_t  brdf_material;                // uint
    std::size_t  lightmap_flags;               // uint - bit 0: bicubic lightmap sampling

    std::size_t  brdf_phi_incident_phi;        // vec2
    // Index into lights[] of the light Shader_debug::shadow_visibility shows
    // (the bucketed UBO slot, Light_projection_transforms::index). With the
    // float below fills the std140 padding between the vec2 above and the
    // vec4 below.
    std::size_t  shadow_debug_light_index;     // uint
    std::size_t  shader_debug_range;           // float - Base_render_parameters::shader_debug_range

    std::size_t  ambient_light;                // vec4

    // Scales of the receiver's minimum shadow bias (doc/erhe/shadows.md
    // "Minimum bias"): x = shadow_bias_texel_scale (the gradient term),
    // y = shadow_bias_origin_scale (the fp32 projection, position and raster
    // terms). From Light_projections.
    std::size_t  shadow_bias_scales;           // vec2
    // The normal-offset lookup's offsets in shadow texels at the receiver
    // (Shadow_bias_mode::normal_offset): x along the geometric normal (times
    // sin of the light angle), y toward the light. From Light_projections.
    std::size_t  shadow_normal_offset;         // vec2

    // Dynamic diffuse global illumination (doc/editor/ddgi.md phase 6). The
    // probe volume rides in this block rather than a binding point of its
    // own: it is small, and every shader that reads the lights also wants
    // the indirect term. Inactive (ddgi_counts.w == 0) means no volume, and
    // the shader keeps the flat ambient term.
    std::size_t  ddgi_grid_origin;             // vec4 (xyz origin)
    std::size_t  ddgi_grid_spacing;            // vec4 (xyz spacing)
    std::size_t  ddgi_counts;                  // uvec4 (xyz probe counts, w enabled)
    std::size_t  ddgi_texels;                  // uvec4 (x irradiance texels, y distance texels, z tiles per atlas row)
    std::size_t  ddgi_params;                  // vec4 (normal bias, view bias, depth sharpness, intensity)

    // The light cluster grid of the pass's view (Light_cluster_grid,
    // doc/plans/clustered_lights.md C2); the single-cluster grid when the
    // view was not binned.
    std::size_t  cluster_clip_from_cluster_relative; // mat4
    std::size_t  cluster_view_origin;                // vec4 (xyz, 0)
    std::size_t  cluster_view_axis;                  // vec4 (xyz, 0)
    std::size_t  cluster_slices;                     // vec4 (scale, bias, near, 0)
    std::size_t  cluster_counts;                     // uvec4 (tiles x, tiles y, slices, 0)

    // The pass's Environment_axis_words (doc/erhe/shader_variants.md "Environment words").
    std::size_t  variant_axes_0;                     // uint
    std::size_t  variant_axes_1;                     // uint
    std::size_t  variant_force_enable;               // uint
    std::size_t  variant_force_disable;              // uint

    Light_struct              light;
    Light_shadowed_struct     shadowed;
    Light_shadow_world_struct shadow_world;
    // Offsets of the unsized arrays in their storage blocks: lights[] in
    // light_array_block (slot order), lights[] in light_shadowed_array_block
    // and transforms[] in light_shadow_world_array_block (shadow record order).
    std::size_t  light_struct;
    std::size_t  shadowed_struct;
    std::size_t  shadow_world_struct;
};

static constexpr uint32_t c_texture_heap_slot_shadow_compare   {0};
static constexpr uint32_t c_texture_heap_slot_shadow_no_compare{1};
// Color-aspect binding for the Shadow_technique_mode::distance R32F distance
// map. Separate from the two depth-aspect shadow samplers above because a
// color texture cannot bind to a depth-aspect combined-image-sampler.
static constexpr uint32_t c_texture_heap_slot_shadow_distance  {2};
// Color-aspect samplerCubeArray binding for omnidirectional point-light
// shadows: an R32F cube-map array storing radial distance from the light, one
// cube (6 faces) per shadow-casting point light. Sampled by direction.
static constexpr uint32_t c_texture_heap_slot_shadow_cube      {3};
// Smallest point shadow cube face resolution. sample_point_light_visibility()
// (erhe_light.glsl) compares against the receiver plane's distance on the
// fetched texel's centre ray; that ray meets every receiver plane R1 admits
// (N . L >= 0.05) in front of the light only while the half-texel diagonal,
// sqrt(2) / resolution rad at a face centre, stays below asin(0.05), which
// needs a resolution of at least 29; 64 leaves 0.018 rad of normal error
// between that and the caster's plane threshold (erhe_point_shadow.glsl,
// doc/erhe/point_light_shadows.md "Receiver bias").
static constexpr int      c_min_point_shadow_resolution        {64};
// Color-aspect sampler2D binding for the baked lightmap atlas
// (doc/editor/lightmap_baking.md phase 5). Bound to the Lightmap_baker's
// atlas when a bake exists, else to a 1x1 black fallback; the fragment
// shader gates sampling on the per-primitive lightmap scale.
static constexpr uint32_t c_texture_heap_slot_lightmap        {4};
// Color-aspect sampler2D bindings for the DDGI probe atlases
// (doc/editor/ddgi.md phase 6): octahedral irradiance (rgba16f), octahedral
// mean / mean-squared distance (rg16f), and one texel per probe carrying
// the relocation offset and the active flag. Bound to the Ddgi_renderer's
// textures when a volume exists, else to 1x1 black fallbacks; the fragment
// shader gates sampling on light_block.ddgi_counts.w.
static constexpr uint32_t c_texture_heap_slot_ddgi_irradiance{5};
static constexpr uint32_t c_texture_heap_slot_ddgi_distance  {6};
static constexpr uint32_t c_texture_heap_slot_ddgi_probe_data{7};
// Depth-aspect compare binding of the 2D shadow map with the linear compare
// sampler: the hardware's 2x2 percentage-closer filter in one fetch, read by
// the normal-offset lookup (Shadow_bias_mode::normal_offset). The nearest
// compare sampler above stays for the derived-bound lookups, whose texel
// selection must be exact.
static constexpr uint32_t c_texture_heap_slot_shadow_compare_linear{8};
// Color-aspect bindings of the shadow tint maps (doc/erhe/shadows.md
// "Transparent shadows"): the tint color and tint depth of the 2D shadow
// maps (sampler2DArray) and of the point cubes (samplerCubeArray). Read
// only by receivers compiled with ERHE_USE_SHADOW_TINT.
static constexpr uint32_t c_texture_heap_slot_shadow_tint           { 9};
static constexpr uint32_t c_texture_heap_slot_shadow_tint_depth     {10};
static constexpr uint32_t c_texture_heap_slot_shadow_cube_tint      {11};
static constexpr uint32_t c_texture_heap_slot_shadow_cube_tint_depth{12};

class Light_interface
{
public:
    Light_interface(erhe::graphics::Device& graphics_device, int max_light_count, const Light_cluster_config& cluster_config);

    // Returns the dedicated shadow sampler for the named role. The
    // comparison-enabled variant uses the comparison op that matches the
    // engine-wide reverse_depth choice (Device::get_reverse_depth());
    // there is no per-call override because both Vulkan portability subset
    // (MoltenVK) and the immutable-sampler descriptor wiring require the
    // direction to be fixed at engine init.
    [[nodiscard]] auto get_sampler(bool compare) const -> const erhe::graphics::Sampler*;

    std::size_t                     max_light_count;
    // The header: counts, ambient, DDGI volume, shadow map sentinels (std140).
    erhe::graphics::Shader_resource light_block;
    erhe::graphics::Shader_resource light_control_block;
    // The light records (std430, readonly, unsized; doc/erhe/scene_renderer.md
    // "Light records"): light_array.lights[slot] (Light_struct),
    // light_shadowed_array.lights[record] (Light_shadowed_struct) and
    // light_shadow_world_array.transforms[record] (Light_shadow_world_struct).
    erhe::graphics::Shader_resource light_array_block;
    erhe::graphics::Shader_resource light_shadowed_array_block;
    erhe::graphics::Shader_resource light_shadow_world_array_block;
    // The light cluster lists (std430, readonly, unsized uint array, layout
    // in light_cluster.hpp): light_cluster.data[].
    erhe::graphics::Shader_resource light_cluster_block;
    Light_cluster_config            cluster_config;
    erhe::graphics::Shader_resource light_struct;
    erhe::graphics::Shader_resource light_shadowed_struct;
    erhe::graphics::Shader_resource light_shadow_world_struct;
    Light_block                     offsets;
    std::size_t                     light_index_offset;
    // Per-pass shadow map resolution in texels: the 2D map's for the
    // VARIANT_SHADOW_DISTANCE caster (Shadow_technique_mode::distance), the
    // cube face's for the VARIANT_SHADOW_CUBE caster; each finds its texel's
    // centre ray from it. 0 outside those passes.
    std::size_t                     shadow_map_resolution_offset;
    erhe::graphics::Sampler         shadow_sampler_compare;
    erhe::graphics::Sampler         shadow_sampler_no_compare;
    erhe::graphics::Sampler         shadow_sampler_compare_linear;
    // Bilinear clamp sampler for the baked lightmap atlas (immutable in the
    // descriptor set layout, like the shadow samplers).
    erhe::graphics::Sampler         lightmap_sampler;
    // Linear, clamped: the tint color maps.
    erhe::graphics::Sampler         shadow_sampler_tint;
    // Bilinear clamp sampler for the DDGI octahedral atlases. The probe data
    // texture shares it; the shader reads that one with texelFetch, which
    // ignores filtering.
    erhe::graphics::Sampler         ddgi_sampler;
};

// A light's shadow view origin and its light matrices relative to it
// (doc/erhe/shadows.md "View-relative positions"): view_origin is the light
// camera position (world_from_light_camera[3]; the light position for spot
// and point lights), the view origin of the light's shadow passes;
// texture_from_view_relative is get_texture_from_clip() times
// get_clip_from_view_relative() of the light camera, composed in double, and
// view_relative_from_texture its double inverse. Identity matrices for point
// lights, which have no single projection.
class Light_view_relative_transforms
{
public:
    glm::vec3 view_origin               {0.0f};
    glm::mat4 texture_from_view_relative{1.0f};
    glm::mat4 view_relative_from_texture{1.0f};
};

// What bounds the fp32 rounding of one shadow caster's vertex positions in
// the caster passes (Light_shadow_limits::caster_vertex_rounding): the
// vertex shader computes each vertex as the upper 3x3 of world_from_node
// times the node-space position plus the node's world translation less the
// pass's view origin (standard.vert, doc/erhe/shadows.md "View-relative
// positions"), so the rounding scales with the products' magnitudes - the
// vertex's distance from its node origin - and with the translation's.
// Gathered per caster mesh: by Draw_list_scene::prepare_shadow_bounds() in
// the prepare phase on the draw-list path, by Shadow_renderer::render() on
// the bucket path.
class Caster_vertex_extent
{
public:
    glm::mat3 world_from_node_linear{1.0f}; // upper 3x3 of the mesh node's world_from_node
    glm::vec3 world_translation     {0.0f}; // world_from_node[3]
    glm::vec3 node_abs_extent       {0.0f}; // largest |coordinate| per axis over the mesh's node-space bounds
};

// The per-light results of Light_projections::apply() that are a function of
// the light's view origin and the caster vertex extents alone, kept between
// applies (doc/erhe/shadows.md "Shadow fit cache"): Light_shadow_limits::
// caster_vertex_rounding, a pass over every caster per shadow-mapped light.
// An entry is reused when the light id, the view origin (bitwise) and the
// extents identity equal the ones it was computed from; a changed extents
// identity forgets every entry, and an entry no apply() used is dropped at
// the end of that apply(). Owned by the caller next to its Light_projections
// producer (one per shadow node), render thread; capacity kept.
class Shadow_fit_cache
{
public:
    void clear();

private:
    friend class Light_projections;

    class Entry
    {
    public:
        std::size_t light_id              {0};
        glm::vec3   view_origin           {0.0f};
        float       caster_vertex_rounding{0.0f};
        uint64_t    apply_serial          {0};
        // Light_projections::light_fit_serials: which computation the
        // entry holds.
        uint64_t    computed_serial       {0};
    };

    void begin_apply(const Caster_extents_identity& extents);
    void end_apply();
    [[nodiscard]] auto find(std::size_t light_id, const glm::vec3& view_origin) -> Entry*;
    // Returns the entry's computed_serial (0 when nothing is kept).
    [[nodiscard]] auto store(std::size_t light_id, const glm::vec3& view_origin, float caster_vertex_rounding) -> uint64_t;

    Caster_extents_identity m_extents{};
    uint64_t                m_apply_serial{0};
    // Monotonic over the cache's lifetime, clear() included.
    uint64_t                m_computed_serial{0};
    std::vector<Entry>      m_entries;
};

// Per-light limits of the shadow map receiver bias, derived once per
// Light_projections::apply() from the light's projection, the caster bounds
// and the receiver filter footprint (doc/erhe/shadows.md "Minimum bias" and
// "The distance technique").
class Light_shadow_limits
{
public:
    // Bound on the fp32 rounding of any caster vertex position this light's
    // shadow passes compute (world units; the position term of the minimum
    // bias, doc/erhe/shadows.md "Minimum bias"): over the casters
    // (Caster_vertex_extent), the length of 4u |linear| |extent| + 5u
    // |translation - view_origin| per component, u = 2^-24. The receiver
    // adds it to its own vertex bound (standard.vert's v_position_rounding).
    // Directional, spot and point lights alike; 0 without casters.
    float caster_vertex_rounding{0.0f};
    // Largest |texture depth| of any caster vertex the rasterizer
    // interpolates in this light's 2D shadow pass: the raster term of the
    // minimum bias is 4u times it. 1 when the pass clips at the depth
    // planes; under depth clamp (directional lights with
    // Shadow_frustum_fit_settings::depth_clamp) the largest |depth| over the
    // caster bounds' corners, at least 1.
    float raster_vertex_depth{1.0f};
    // The distance technique's ray spread condition holds for this light:
    // every tap ray of the filter lies within the angle the receiver's
    // grazing limit leaves (always for directional lights; for a spot light
    // iff the map has get_spot_distance_min_resolution() texels). A spot
    // light without it is sampled with the depth technique.
    bool  distance_rays_valid{true};
};

// Smallest 2D shadow map resolution (texels per edge) at which the distance
// technique's validity margin holds for a spot light with the given outer
// cone (full angle, radians) and receiver filter footprint
// (doc/erhe/shadows.md "The distance technique", validity): the taps of a
// lookup reach (tap_reach + 1/256) texels (L-inf) from the receiver's own
// ray, which fan out by at most sqrt(2) (tap_reach + 1/256) 2 tan(fov / 2) / N
// rad around it, and that has to stay below 0.025, the part of the 0.05
// grazing limit the determined-plane rule leaves over the receiver normal's
// error. The spot frustum is the cone widened by the coverage margin M, so
// 2 tan(fov / 2) / N = 2 tan(outer / 2) / (N - 2 M). Infinity for a cone of
// 180 degrees or wider.
[[nodiscard]] auto get_spot_distance_min_resolution(float outer_spot_angle, erhe::scene::Shadow_map_footprint footprint) -> float;

// The light records and the light cluster lists of one view for one frame
// (doc/plans/clustered_lights.md C3), written once by Light_buffer::
// write_view() and bound by every pass of the view. The ranges are closed and
// released when written: the ring reclaims them once the frame completes, and
// the frame's passes bind them until then.
class Light_view_buffers
{
public:
    // Empties the buffers (the next update() writes its own light array and
    // the single-cluster grid).
    void reset();

    bool                              written{false};
    Light_cluster_grid                grid{};
    erhe::graphics::Ring_buffer_range lights;
    erhe::graphics::Ring_buffer_range shadowed;
    erhe::graphics::Ring_buffer_range shadow_worlds;
    // CPU_write (CPU binning, compact lists; the single-cluster grid) or
    // GPU_access (GPU binning, fixed-offset lists, written by the binning
    // dispatch before the frame's first pass).
    erhe::graphics::Ring_buffer_range clusters;
};

// Selects camera for which the shadow frustums are fitted
class Light_projections
{
public:
    // Computes the per-slot light projection transforms for the resolved
    // light set (Light_set: which lights are shaded, in light UBO slot order,
    // and which of them are shadow-mapped). light_projection_transforms[i]
    // is slot i; shadow_index / point_shadow_index are the 2D shadow map
    // layer / point shadow cube of the slot (max() when not shadow-mapped).
    // in_shadow_map_texture may be null (no shadow map: Light_buffer writes
    // the "no shadow map" sentinel and every light shades unshadowed).
    // shadow_map_footprint is the receiver filter footprint of the 2D shadow
    // maps; the directional fit and the spot projection keep their covered
    // receivers its coverage margin inside the map. in_caster_vertex_extents
    // (one per caster mesh, in any order) bound every light's caster vertex
    // rounding (Light_shadow_limits::caster_vertex_rounding).
    void apply(
        const Light_set&                                light_set,
        const erhe::scene::Camera_snapshot*             main_camera,
        const erhe::math::Viewport&                     main_camera_viewport,
        const erhe::math::Viewport&                     light_texture_viewport,
        const std::shared_ptr<erhe::graphics::Texture>& in_shadow_map_texture,
        bool                                            reverse_depth,
        erhe::math::Depth_range                         depth_range,
        const erhe::math::Coordinate_conventions&       conventions = erhe::math::Coordinate_conventions{},
        std::span<const erhe::math::Aabb>               in_caster_world_aabbs = {},
        std::span<const erhe::math::Aabb>               in_receiver_world_aabbs = {},
        const erhe::scene::Shadow_frustum_fit_settings* fit_settings = nullptr,
        erhe::scene::Shadow_map_footprint               shadow_map_footprint = erhe::scene::Shadow_map_footprint{},
        std::span<const Caster_vertex_extent>           in_caster_vertex_extents = {},
        Shadow_fit_cache*                               fit_cache = nullptr,
        const Caster_extents_identity&                  caster_extents_identity = Caster_extents_identity{}
    );

    // Forget the resolution of the previous apply(). The slot entries point
    // at the Light_set's snapshots (Light_projection_transforms::light), so a
    // resolution must never outlive the frame that produced it: a producer
    // that can return without applying (Shadow_render_node has several such
    // exits) clears first, and a consumer then reads an empty set instead of
    // pointers into snapshots the next resolve() may have replaced. Buffers
    // keep their capacity.
    void clear();

    // Shadow_renderer::render() calls one of these after apply():
    // report_distance_fallbacks() with the distance technique active (logs
    // each shadow-mapped spot light whose Light_shadow_limits::
    // distance_rays_valid changed since the previous call),
    // reset_distance_fallbacks() otherwise.
    void report_distance_fallbacks();
    void reset_distance_fallbacks();

    // Debug / tooling lookup by light id (erhe::Item_base::get_id(); linear).
    // Hot paths index light_projection_transforms by slot instead.
    // Warning: Returns pointer to element of member vector. That pointer
    //          should remain stable as long as Light_projections stays
    //          alive.
    [[nodiscard]] auto get_light_projection_transforms_for_light_id(std::size_t light_id) -> erhe::scene::Light_projection_transforms*;
    [[nodiscard]] auto get_light_projection_transforms_for_light_id(std::size_t light_id) const -> const erhe::scene::Light_projection_transforms*;

    erhe::scene::Light_projection_parameters              parameters;
    // Slot-ordered (== light UBO slot); copied layout from the Light_set the
    // last apply() ran with. light_partition is what the forward pass shades
    // with (shader variant light loop bounds); shadow_map_2d_slots /
    // point_shadow_slots are the shadow-mapped slots in shadow layer / cube
    // order (Shadow_renderer iterates these).
    std::vector<erhe::scene::Light_projection_transforms> light_projection_transforms;
    // Parallel to light_projection_transforms: composed once per apply(), so
    // the per-pass Light_buffer::update() only copies them. Only the
    // shadow-mapped slots are composed (they go to the shadow records); the
    // other slots keep the default-constructed values.
    std::vector<Light_view_relative_transforms>           light_view_relative_transforms;
    // Parallel to light_projection_transforms as well: the per-light bias
    // limits (Light_shadow_limits), derived once per apply() for the
    // shadow-mapped slots; the other slots keep the defaults.
    std::vector<Light_shadow_limits>                      light_shadow_limits;
    // Parallel as well: 1 where apply() took the slot's caster vertex
    // rounding from the Shadow_fit_cache instead of computing it, and the
    // count of such slots; and which computation the slot's value is (the
    // cache's serial: equal for two frames means the second reused the
    // first's, 0 without a cache or when nothing is kept).
    std::vector<uint8_t>                                  light_fit_reused;
    std::vector<uint64_t>                                 light_fit_serials;
    std::size_t                                           fit_reused_count{0};
    // Ids of the shadow-mapped spot lights whose distance_rays_valid was
    // false at this / the previous report_distance_fallbacks(), for one log
    // line per change. The validity depends jointly on the map resolution,
    // the filter and the light's cone, which no single change notification
    // covers, so the report compares with its previous result (a log-only
    // comparison; the validity itself is derived with the projection);
    // buffers keep their capacity.
    std::vector<std::size_t>                              distance_fallback_light_ids;
    std::vector<std::size_t>                              previous_distance_fallback_light_ids;
    Light_layer_partition                                 light_partition{};
    std::vector<std::size_t>                              shadow_map_2d_slots;
    std::vector<std::size_t>                              point_shadow_slots;
    std::shared_ptr<erhe::graphics::Texture>              shadow_map_texture;
    // Shadow_technique_mode::distance R32F distance map (the caster planes'
    // light distances on the texel centre rays). Null for the depth technique; the receiver
    // then samples shadow_map_texture through the depth samplers instead.
    std::shared_ptr<erhe::graphics::Texture>              shadow_distance_texture;
    // Omnidirectional point-light shadows: R32F cube-map array of radial
    // distances (one cube / 6 faces per shadow-casting point light). Null when
    // no point shadows are configured; the receiver then binds the fallback
    // cube and the point shadow-mapped light count is zero.
    std::shared_ptr<erhe::graphics::Texture>              shadow_cube_texture;
    // Transparent shadows: the tint color and tint depth maps beside
    // shadow_map_texture and beside shadow_cube_texture. Set by the producer
    // only in a frame whose shadow lists hold a tint caster; a pass with
    // either pair set compiles its receivers with USE_SHADOW_TINT.
    std::shared_ptr<erhe::graphics::Texture>              shadow_tint_texture;
    std::shared_ptr<erhe::graphics::Texture>              shadow_tint_depth_texture;
    std::shared_ptr<erhe::graphics::Texture>              shadow_cube_tint_texture;
    std::shared_ptr<erhe::graphics::Texture>              shadow_cube_tint_depth_texture;

    [[nodiscard]] auto has_shadow_tint() const -> bool
    {
        return static_cast<bool>(shadow_tint_texture) || static_cast<bool>(shadow_cube_tint_texture);
    }

    // Frame-lifetime backing storage for parameters.fit_debug_out; parallel
    // to light_projection_transforms, and resized (then filled by the fit)
    // only when fit_settings->collect_debug is enabled - with the setting off
    // the fit performs no debug-collection work at all, so the algorithm can
    // be profiled on its own. (parameters' AABB spans are not backed here;
    // they point at caller storage during apply() and are reset before it
    // returns.)
    std::vector<erhe::scene::Shadow_frustum_fit_debug_data> fit_debug_data;

    // Cross-light cache for the light-independent part of the receiver cull
    // volume build (see Shadow_fit_receiver_cache). Invalidated at the start
    // of each apply() pass; buffers keep their capacity across frames.
    erhe::scene::Shadow_fit_receiver_cache fit_receiver_cache;

    // Persistent scratch buffers for the per-light tight fit (see
    // Shadow_fit_scratch). Cleared (capacity kept) by the fit at point of
    // use, so steady-state fits perform no heap allocations.
    erhe::scene::Shadow_fit_scratch fit_scratch;

    // Scales of the receiver's minimum shadow bias (doc/erhe/shadows.md
    // "Minimum bias"), set by Shadow_renderer::render() from its
    // Render_parameters and written to light_block.shadow_bias_scales by
    // Light_buffer::update(). 1 is the derived bound.
    float                                                 shadow_bias_texel_scale {1.0f};
    float                                                 shadow_bias_origin_scale{1.0f};

    // The normal-offset lookup's offsets in shadow texels (Shadow_bias_mode::
    // normal_offset; light_block.shadow_normal_offset) and the point shadow
    // cube face resolution its texel size derives from; set by
    // Shadow_renderer::render() from its Render_parameters.
    float                                                 shadow_normal_offset_texels{1.0f};
    float                                                 shadow_constant_bias_texels{1.0f};
    int                                                   point_shadow_resolution{0};

    // TODO A bit hacky injection of these parameters..
    // This frame's light array and cluster lists of the view, when
    // Light_buffer::write_view() wrote them after apply(); apply() and
    // clear() reset them.
    Light_view_buffers                                    view_buffers;

    float                                                 brdf_phi         {0.0f};
    float                                                 brdf_incident_phi{0.0f};
    // Pre-resolved slot of the BRDF slice material in the set that pass binds.
    // A slot, not a Material: a material has no slot of its own - only a slot
    // per Material_set it belongs to - so it has to be resolved against the
    // set the pass will bind, which only the caller knows (D5).
    uint32_t                                              brdf_material_slot{0};
};

// The probe volume the forward pass samples. Mirrors the fitted grid of the
// field's producer; a default-constructed instance (counts 0) means "no
// volume", which the shader reads as DDGI off. Probe (x, y, z) has the atlas
// tile index x + counts.x * (z + counts.z * y), wrapped into rows of
// tiles_per_row tiles (res/shaders/erhe_ddgi_tiles.glsl).
class Ddgi_parameters
{
public:
    glm::vec3  grid_origin    {0.0f};
    glm::vec3  grid_spacing   {1.0f};
    glm::ivec3 grid_counts    {0};
    int        irradiance_texels{0};
    int        distance_texels  {0};
    int        tiles_per_row    {0};
    float      normal_bias    {0.0f};
    float      view_bias      {0.0f};
    float      depth_sharpness{50.0f};
    float      intensity      {1.0f};

    [[nodiscard]] auto is_valid() const -> bool
    {
        return (grid_counts.x > 1) && (grid_counts.y > 1) && (grid_counts.z > 1) && (tiles_per_row > 0);
    }
};

// The ranges one Light_buffer::update() writes: the light_block header, the
// three light record arrays and the light_cluster_block lists. Bound together by bind_light_buffer() and
// released together.
class Light_buffer_ranges
{
public:
    void release();

    erhe::graphics::Ring_buffer_range header;
    // Written by this update(), or empty when the projections carry the
    // view's buffers (Light_view_buffers), which view_buffers then points at.
    erhe::graphics::Ring_buffer_range lights;
    erhe::graphics::Ring_buffer_range shadowed;
    erhe::graphics::Ring_buffer_range shadow_worlds;
    erhe::graphics::Ring_buffer_range clusters;
    const Light_view_buffers*         view_buffers{nullptr};
};

class Light_buffer
{
public:
    // init_command_buffer must be in recording state. Light_buffer
    // records the fallback-shadow-texture clear into it; the caller
    // must end + submit the cb (and wait) before the texture is sampled.
    Light_buffer(
        erhe::graphics::Device&         graphics_device,
        erhe::graphics::Command_buffer& init_command_buffer,
        Light_interface&                light_interface
    );

    // Render phase, once per view and frame after the view's
    // Light_projections::apply(), outside any render pass: writes the view's
    // light array and light cluster lists into light_projections.view_buffers
    // (doc/plans/clustered_lights.md C3, C4). The lights are binned into the
    // cluster grid of cluster_view when the partition's light shading is
    // clustered and cluster_view names a camera, by the GPU binner when
    // binning selects gpu and it can (Light_view_binning), else by the CPU
    // binner; otherwise the view gets the single-cluster grid. The stats go
    // to binning.view_state.
    void write_view(
        Light_projections&        light_projections,
        const Light_cluster_view& cluster_view,
        const Light_view_binning& binning = Light_view_binning{}
    );

    // Writes the light header from the resolved slots in light_projections
    // (Light_projections::apply), and binds the view's light array and
    // cluster lists when write_view() wrote them; otherwise writes its own
    // light array and the single-cluster grid. Null light_projections writes
    // no lights. A light array holds the shaded lights only, at least one
    // (zero) entry so the storage range is never empty.
    auto update(
        const Light_projections* light_projections,
        const glm::vec3&         ambient_light,
        uint32_t                 lightmap_flags = 0u, // bit 0: bicubic lightmap sampling
        const Ddgi_parameters*   ddgi            = nullptr,
        uint32_t                 shadow_debug_light_index = 0u, // light slot Shader_debug::shadow_visibility shows
        float                    shader_debug_range = 1.0f,   // Base_render_parameters::shader_debug_range
        const Environment_axis_words& environment_axis_words = Environment_axis_words{} // zero: the pass draws no run-time environment axis
    ) -> Light_buffer_ranges;

    // Bind the DDGI probe atlases (or the 1x1 black fallbacks when null) to
    // the s_ddgi_* sampler bindings. Called alongside bind_lightmap by
    // renderers whose fragment shaders can sample the probe volume.
    void bind_ddgi(
        erhe::graphics::Render_command_encoder& encoder,
        const erhe::graphics::Texture*          irradiance_texture,
        const erhe::graphics::Texture*          distance_texture,
        const erhe::graphics::Texture*          probe_data_texture
    );

    // Bind the shadow map textures to the s_shadow_compare and
    // s_shadow_no_compare sampler bindings declared in the bind group layout.
    // Callers that read shadows in their fragment shader (e.g. forward
    // renderer) must call this before draw; callers that don't (e.g. shadow
    // renderer, texel renderer) can skip it.
    void bind_shadow_samplers(
        erhe::graphics::Render_command_encoder& encoder,
        const Light_projections*                light_projections
    );

    // Bind the baked lightmap atlas (or the 1x1 black fallback when null)
    // to the s_lightmap sampler binding. Called alongside
    // bind_shadow_samplers by renderers whose fragment shaders can sample
    // the lightmap.
    void bind_lightmap(
        erhe::graphics::Render_command_encoder& encoder,
        const erhe::graphics::Texture*          lightmap_texture
    );

    auto update_control(
        std::size_t light_index,
        float       shadow_map_resolution = 0.0f
    ) -> erhe::graphics::Ring_buffer_range;

    void bind_light_buffer  (erhe::graphics::Command_encoder& encoder, const Light_buffer_ranges& ranges);
    void bind_control_buffer(erhe::graphics::Command_encoder& encoder, const erhe::graphics::Ring_buffer_range& range);

private:
    [[nodiscard]] auto get_light_count       (const Light_projections* light_projections) const -> std::size_t;
    [[nodiscard]] auto get_shadow_count(const Light_projections* light_projections, std::size_t light_count) const -> std::size_t;
    [[nodiscard]] auto get_array_bytes (std::size_t offset, const erhe::graphics::Shader_resource& record, std::size_t count) const -> std::size_t;
    // Writes the three light record arrays of light_count shaded lights and
    // shadow_count shadow-mapped ones into out_lights, out_shadowed and
    // out_shadow_worlds (each at least one zero record).
    void write_light_records(
        const Light_projections*         light_projections,
        std::size_t                      light_count,
        std::size_t                      shadow_count,
        erhe::graphics::Ring_buffer_range& out_lights,
        erhe::graphics::Ring_buffer_range& out_shadowed,
        erhe::graphics::Ring_buffer_range& out_shadow_worlds
    );

    erhe::graphics::Device&                  m_graphics_device;
    Light_interface&                         m_light_interface;
    erhe::graphics::Ring_buffer_client       m_light_buffer;
    erhe::graphics::Ring_buffer_client       m_light_array_buffer;
    erhe::graphics::Ring_buffer_client       m_light_shadowed_buffer;
    erhe::graphics::Ring_buffer_client       m_light_shadow_world_buffer;
    erhe::graphics::Ring_buffer_client       m_light_cluster_buffer;
    Light_cluster_binner                     m_binner;
    erhe::graphics::Ring_buffer_client       m_control_buffer;
    std::shared_ptr<erhe::graphics::Texture> m_fallback_shadow_texture;
    // 1x1 black textures bound to the three s_ddgi_* slots whenever no probe
    // volume exists, so the bindings always have a valid texture.
    std::shared_ptr<erhe::graphics::Texture> m_fallback_ddgi_rgba_texture;
    std::shared_ptr<erhe::graphics::Texture> m_fallback_ddgi_rg_texture;
    // 1x1 R32F color texture bound to s_shadow_distance whenever no distance
    // map is active (depth technique), so the color-aspect binding always has
    // a valid texture. Mirrors m_fallback_shadow_texture for the depth path.
    std::shared_ptr<erhe::graphics::Texture> m_fallback_distance_texture;
    // 1x1 R32F cube-map array (6 layers) bound to s_shadow_cube whenever no
    // point shadows are configured, so the samplerCubeArray binding always has
    // a valid texture. Cleared to a large distance (every sample reads "lit").
    std::shared_ptr<erhe::graphics::Texture> m_fallback_point_cube_texture;
    // 1x1 black RGBA32F bound to s_lightmap when no baked lightmap exists;
    // the per-primitive lightmap scale gate normally short-circuits before
    // sampling, so the content only matters defensively.
    std::shared_ptr<erhe::graphics::Texture> m_fallback_lightmap_texture;
};

} // namespace erhe::scene_renderer
