#pragma once

#include "erhe_graphics/fragment_outputs.hpp"
#include "erhe_scene_renderer/shadow_caster_class.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/sampler.hpp"
#include "erhe_graphics/state/vertex_input_state.hpp"
#include "erhe_dataformat/dataformat.hpp"
#include "erhe_math/aabb.hpp"
#include "erhe_math/viewport.hpp"
#include "erhe_scene_renderer/camera_buffer.hpp"
#include "erhe_scene_renderer/cull_lanes.hpp"
#include "erhe_scene_renderer/draw_indirect_buffer.hpp"
#include "erhe_scene_renderer/draw_list.hpp"
#include "erhe_scene_renderer/joint_buffer.hpp"
#include "erhe_scene_renderer/light_buffer.hpp"
#include "erhe_scene_renderer/material_set.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_scene_renderer/primitive_buffer.hpp"
#include "erhe_scene_renderer/render_bucket_snapshot.hpp"
#include "erhe_scene_renderer/shadow_extra_casters.hpp"

#include <array>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace erhe::graphics {
    class Command_buffer;
    class Render_pass;
    class Device;
    class Sampler;
    class Texture;
    class Vertex_input_state;
}
namespace erhe::scene {
    using Layer_id = uint64_t;
    class Camera;
    class Light;
    class Light_snapshot;
    class Mesh;
    class Mesh_primitive;
}
namespace erhe::primitive {
    class Buffer_mesh;
}

namespace erhe::scene_renderer {

class Draw_indirect_buffer;
class Draw_list_scene;
class Light_set;
class Mesh_memory;
class Program_interface;
class Render_bucket;
class Render_pipeline_batch;
class Shadow_bounds;
class Shader_variant_cache;

// Face culling used while rasterizing shadow casters into the shadow map.
// cull_back (the default) keeps front faces: the lit face of a receiver is
// in the map, the receiver's minimum bias resolves that tie, and
// single-sided geometry casts from the side facing the light. cull_front
// keeps only back faces: where a caster touches a receiver (a box resting
// on a floor, a wall on a floor) its back face meets or is coplanar with
// the receiver, so the shadow leaks at the contact (doc/erhe/shadows.md
// "Shadow pass mechanics"). cull_none rasterizes both sides; on closed
// meshes it stores what cull_back stores at twice the rasterized faces.
// The values index Shadow_renderer's per-cull-mode caster pipelines, so
// keep them contiguous from 0 and in sync with the editor's Shadow_cull_mode
// codegen enum (src/editor/config/definitions/shadow_cull_mode.py).
enum class Shadow_cull_mode : unsigned int
{
    cull_front = 0,
    cull_back  = 1,
    cull_none  = 2
};
inline constexpr std::size_t shadow_cull_mode_count = 3;

// The draw-list occluder keys Shadow_renderer::prewarm_pipelines() requests.
enum class Shadow_occluder_keys : unsigned int
{
    every_format = 0, // every caster vertex format, also those no mesh has yet
    given_meshes = 1  // the formats of the given meshes alone
};

// What the draw-list path of one Shadow_renderer::render() drew and culled,
// per shadow pass: one entry per 2D shadow layer (indexed by
// Light_projection_transforms::shadow_index), one per point cube (by
// point_shadow_index, the six faces summed) and one per cube face (by
// point_shadow_index * 6 + face, faces in the order +X -X +Y -Y +Z -Z),
// plus the total. Per cube, the faces that had no surviving caster after
// culling and drew nothing (bit f for face f; all six bits: the whole cube
// drew nothing). Empty on the bucket path. The vectors keep their capacity
// across frames.
//
// Under Cull_classification::gpu with GPU-generated shadow commands
// (doc/plans/culling.md phase 6) the CPU counts no entries: the entry and
// culled counts are those of the GPU count readback of an earlier, retired
// frame (Draw_list_scene::get_retired_gpu_shadow_counts(), frames in flight
// late), laid out by that frame's passes, and gpu_counts_frame_index names
// the frame; before the first readback they are zero. Draw list and draw
// call counts are the frame's own (every chunk of a drawn list is one count
// draw), and so are the skipped faces.
class Shadow_draw_statistics
{
public:
    void clear();

    std::vector<Draw_statistics> shadow_map_2d;
    std::vector<Draw_statistics> point_cubes;
    std::vector<Draw_statistics> point_cube_faces;
    std::vector<uint8_t>         point_cube_skipped_faces;
    Draw_statistics              total{};
    // Passes the shadow map cache kept from an earlier frame (not drawn):
    // per 2D layer (1 = kept), per cube the kept faces (bit f for face f),
    // and their count. Kept passes add nothing to the counts above.
    std::vector<uint8_t>         shadow_map_2d_cached;
    std::vector<uint8_t>         point_cube_cached_faces;
    std::size_t                  cached_pass_count{0};
    // How often the owner of the shadow map cache has drawn each pass
    // since the cache was created (cumulative, with a cache only): per 2D
    // layer and per cube face (index cube * 6 + face). A count that moved
    // between two reads was drawn in between, whatever the frames read.
    std::vector<uint32_t>        shadow_map_2d_draw_counts;
    std::vector<uint32_t>        point_cube_face_draw_counts;
    // The frame whose GPU counts the entry and culled counts are (GPU
    // command path only).
    std::optional<uint64_t>      gpu_counts_frame_index{};
};

// The contents the shadow maps of one owner (a set of 2D layers and point
// cubes) hold, so Shadow_renderer::draw() redraws only the passes whose
// inputs changed (doc/erhe/shadows.md "Shadow map cache"). A pass - a 2D
// layer or a cube face - is kept when the frame's configuration (the
// textures, the rasterizer and technique settings, the viewports, the layer
// selection and the draw-list scene) equals the one it was drawn under, its
// light, matrix and culling view equal its own, no draw-list change
// since it was drawn reaches its culling view
// (Draw_list_content_changes; skinned objects by their posed bounds), and
// its casters' levels of detail are the ones it was drawn with: a pass
// without a LOD column drew the template range and keeps it while its view
// has none; a pass with a column is kept only while its column's levels
// did not change in any frame since it was drawn
// (Draw_list_scene::get_lod_column_change(), checked every frame;
// doc/plans/lod_gpu_selection.md section 4). Any
// change of the configuration (the extra casters' serial included) forgets
// every pass. The draw-list path only.
// Owned by the caller next to the textures; clear() when they are
// reallocated. Render thread.
class Shadow_map_cache
{
public:
    void clear();

private:
    friend class Shadow_renderer;
    friend class Shadow_map_cache_test;

    class Configuration
    {
    public:
        [[nodiscard]] auto operator==(const Configuration& other) const -> bool = default;

        const erhe::graphics::Texture*      texture             {nullptr};
        const erhe::graphics::Texture*      distance_texture    {nullptr};
        const erhe::graphics::Texture*      point_cube_texture  {nullptr};
        const erhe::graphics::Texture*      tint_texture        {nullptr};
        const erhe::graphics::Texture*      tint_depth_texture  {nullptr};
        const erhe::graphics::Texture*      point_cube_tint_texture      {nullptr};
        const erhe::graphics::Texture*      point_cube_tint_depth_texture{nullptr};
        // Render_parameters::tint_material_serial (0 without tint maps).
        uint64_t                            tint_material_serial{0};
        float                               depth_bias_constant {0.0f};
        float                               depth_bias_slope    {0.0f};
        Shadow_cull_mode                    cull_mode           {Shadow_cull_mode::cull_back};
        bool                                use_distance        {false};
        bool                                use_depth_clamp     {false};
        bool                                reverse_depth       {true};
        erhe::math::Depth_range             depth_range         {erhe::math::Depth_range::zero_to_one};
        int                                 border_texels       {0};
        erhe::math::Viewport                light_camera_viewport{};
        erhe::math::Viewport                point_shadow_viewport{};
        // Draw_list_content_changes::scene_instance.
        uint64_t                            scene_instance      {0};
        // Render_parameters::caster_filter: other casters, other maps.
        erhe::Item_filter                   caster_filter       {shadow_caster_filter};
        // Render_parameters::extra_casters and its get_serial() (0 without).
        const IShadow_extra_casters*        extra_casters       {nullptr};
        uint64_t                            extra_casters_serial{0};
    };
    // The levels of detail a pass drew: the template range (its view had
    // no LOD column), or its column's selected levels.
    enum class Pass_levels : uint8_t
    {
        template_range,
        selected
    };
    class Pass
    {
    public:
        std::size_t     light_id        {0};
        glm::mat4       clip_from_world {1.0f};
        // The culling view the pass was drawn with: the entries it drew are
        // the ones whose bounds this view keeps.
        Cull_view_tests view            {};
        Pass_levels     levels          {Pass_levels::template_range};
        // selected: the last frame whose levels the map holds (the frame
        // that drew the pass, or kept it with its column unchanged).
        uint64_t        lod_frame_index {0};
        bool            valid           {false};
        // The pass drew a USE_WIND entry (Draw_statistics::wind_casters).
        bool            wind_casters    {false};
    };
    // Whether a drawn pass holds a swaying caster.
    enum class Pass_wind : uint8_t
    {
        rest,
        wind_casters
    };
    static void forget_wind_casters(std::vector<Pass>& passes);
    // Whether the pass's extra casters drew all they hold.
    enum class Pass_extra_casters : uint8_t
    {
        complete,
        pending
    };

    // Forgets the passes a configuration, content or wind change reaches (doc/erhe/shadows.md "Shadow map cache").
    void begin_frame(
        const Configuration&                     configuration,
        std::span<const erhe::scene::Layer_id>   layers,
        const Draw_list_content_changes&         content,
        const erhe::Item_filter&                 filter,
        const Wind_parameters&                   wind
    );
    // How a pass selects the changed boxes' entries: culled by its view
    // (non-skinned entries), or never culled (skinned entries: the pass
    // draws whatever of them its clip volume holds, which a cube face's
    // octant and the sphere through its far corners bound, not its range
    // sphere).
    enum class Entry_culling : uint8_t
    {
        culled,
        unculled
    };
    void forget_reached(std::vector<Pass>& passes, const Draw_list_bounds& changed_bounds, Entry_culling entry_culling);
    // lod_change: the pass's view's level change in frame_index
    // (Draw_list_scene::get_lod_column_change()).
    [[nodiscard]] auto is_kept(
        const std::vector<Pass>& passes,
        std::size_t              index,
        std::size_t              light_id,
        const glm::mat4&         clip_from_world,
        const Cull_view_tests&   view,
        Lod_column_change        lod_change,
        uint64_t                 frame_index
    ) const -> bool;
    // A pass is_kept() kept in frame_index: its levels are those of the
    // frame.
    static void keep(std::vector<Pass>& passes, std::size_t index, uint64_t frame_index);
    void store(
        std::vector<Pass>&     passes,
        std::size_t            index,
        std::size_t            light_id,
        const glm::mat4&       clip_from_world,
        const Cull_view_tests& view,
        Lod_column_change      lod_change,
        uint64_t               frame_index,
        Pass_wind              pass_wind,
        // pending: stored as not kept, so the pass is drawn again.
        Pass_extra_casters     pass_extra_casters
    );
    static void count_drawn(std::vector<uint32_t>& draw_counts, std::size_t index);

    Configuration                       m_configuration{};
    std::vector<erhe::scene::Layer_id>  m_layers;
    // False until the first begin_frame() after construction or clear().
    bool                                m_usable{false};
    // The content serial of the draw lists the valid passes were drawn
    // from or kept through.
    uint64_t                            m_content_serial{0};
    // The wind the valid passes' swaying casters were drawn with: all zero
    // for a zero wind velocity, under which no time moves them.
    Wind_parameters                     m_wind{};
    std::vector<Pass>                   m_passes_2d;
    std::vector<Pass>                   m_cube_faces;
    cull_lanes::View_reach_scratch      m_reach_scratch;
    // The flags changes the caster filter tells apart (capacity kept).
    Draw_list_bounds                    m_filtered_flag_changes;
    // Shadow_draw_statistics::shadow_map_2d_draw_counts /
    // point_cube_face_draw_counts (kept by clear()).
    std::vector<uint32_t>               m_draw_counts_2d;
    std::vector<uint32_t>               m_draw_counts_cube;
};

class Shadow_renderer
{
public:
    static const int shadow_texture_unit_compare{0};
    static const int shadow_texture_unit_no_compare{1};

    Shadow_renderer(
        erhe::graphics::Device&         graphics_device,
        erhe::graphics::Command_buffer& init_command_buffer,
        Mesh_memory&                    mesh_memory,
        Program_interface&              program_interface,
        Shader_variant_cache&           shader_variant_cache
    );
    ~Shadow_renderer() noexcept;

    // Public API
    class Render_parameters
    {
    public:
        // The cb is in recording state. Shadow_renderer creates a
        // Render_command_encoder + Scoped_render_pass against this cb
        // for each light, drawing shadow casters into the shadow map
        // attachments.
        erhe::graphics::Command_buffer&          command_buffer;
        const erhe::scene::Camera_snapshot*      view_camera{nullptr}; // the render phase's copy of the view camera
        const erhe::math::Viewport               view_camera_viewport;
        const erhe::math::Viewport               light_camera_viewport;
        std::shared_ptr<erhe::graphics::Texture> texture{};
        const std::vector<
            std::unique_ptr<erhe::graphics::Render_pass>
        >&                                       render_passes;
        const std::initializer_list<
            const std::span<
                const std::shared_ptr<erhe::scene::Mesh>
            >
        >&                                                                 mesh_spans;
        // The scene's resolved light set (Light_set::resolve() with the
        // active Light_count_limits): the shadow-mapped slots are rendered,
        // one 2D layer / render pass per shadow_map_2d_slots entry (must not
        // exceed render_passes.size()) and one cube per point_shadow_slots
        // entry (6 passes each in point_cube_render_passes).
        const Light_set&                                                   light_set;
        std::span<const Joint_pose>                                        joint_poses{}; // the frame's posed joints (Joint_poses::capture)
        // The material slot space this shadow pass resolves through, already
        // updated for this frame (D5): the scene root's FORWARD set when this
        // call takes the bucket path, the Draw_list_scene's own set when it
        // takes the draw-list path. Filled by Shadow_render_node, which is
        // where that choice is already made.
        Material_set*                                                      material_source{nullptr};
        Light_projections&                                                 light_projections;
        bool                                                               reverse_depth{true};
        erhe::math::Depth_range                                            depth_range{erhe::math::Depth_range::zero_to_one};
        erhe::math::Coordinate_conventions                                 conventions;
        // The wind of the foliage animation, written to every pass's camera UBO.
        Wind_parameters                                                    wind_parameters{};

        // Optional tight directional shadow frustum fit settings;
        // nullptr gives the legacy stable fit. Must outlive the render call.
        const erhe::scene::Shadow_frustum_fit_settings*                    fit_settings{nullptr};

        // Receiver filter footprint of the 2D shadow maps (from the filter
        // the passes sampling them use): sets the empty scissor border width
        // and the coverage margin of the directional fit and spot projection
        // (doc/erhe/shadows.md "Empty border and receiver coverage").
        erhe::scene::Shadow_map_footprint                                  shadow_map_footprint{};

        // Rasterizer (hardware) depth bias applied while rendering the shadow
        // map -- a caster-side acne / peter-panning control, orthogonal to the
        // receiver-side bias in the forward shader. Both default to 0 (no
        // bias). Signed toward the light: negative moves the stored caster
        // depth away from the light under either depth convention (render()
        // converts to the device's depth direction before
        // Render_command_encoder::set_depth_bias()).
        float                                                              depth_bias_constant{0.0f};
        float                                                              depth_bias_slope{0.0f};

        // Scales of the receiver-side minimum bias (doc/erhe/shadows.md
        // "Minimum bias"): texel scales the normal error x tap reach term,
        // origin the fp32 projection / position / raster terms; 1 is the
        // derived bound. Stored into light_projections for the passes that
        // sample this shadow map.
        float                                                              shadow_bias_texel_scale{1.0f};
        float                                                              shadow_bias_origin_scale{1.0f};

        // The normal-offset lookup's offsets in shadow texels at the receiver
        // (Shadow_bias_mode::normal_offset, doc/erhe/shadows.md "Normal
        // offset bias"): along the geometric normal, and toward the light.
        float                                                              shadow_normal_offset_texels{1.0f};
        float                                                              shadow_constant_bias_texels{1.0f};

        // Face culling for the shadow caster pass; selects one of the
        // per-cull-mode pipelines. Defaults to cull_back (front faces only).
        Shadow_cull_mode                                                   cull_mode{Shadow_cull_mode::cull_back};

        // Shadow_technique_mode::distance support. When use_distance is true the
        // caster runs a fragment shader (VARIANT_SHADOW_DISTANCE) that writes
        // its primitive plane's light distance on each texel's centre ray into
        // distance_texture (color attachment of the render passes), and the
        // receiver compares its own plane on the same rays against it
        // (doc/erhe/shadows.md "The distance technique"). Defaults keep the
        // depth technique.
        std::shared_ptr<erhe::graphics::Texture>                           distance_texture{};
        bool                                                               use_distance{false};

        // Transparent shadows (doc/erhe/shadows.md "Transparent shadows").
        // Non-null: the tint color and tint depth maps beside texture, the
        // color attachments of render_passes after distance_texture. The
        // passes then draw the Shadow_caster_class::tint casters into them.
        std::shared_ptr<erhe::graphics::Texture>                           tint_texture{};
        std::shared_ptr<erhe::graphics::Texture>                           tint_depth_texture{};
        // Moves when a material the tint casters read changes (the caller:
        // Material_set::get_tint_caster_serial()); a moved value redraws every pass.
        uint64_t                                                           tint_material_serial{0};

        // Omnidirectional point-light shadows. point_cube_texture is the R32F
        // texture_cube_map_array (one cube / 6 faces per shadow-casting point
        // light); point_cube_render_passes holds 6 * point_shadow_light_count
        // render passes, the cube face for dense point index p / face f being
        // pass [6*p + f]. point_shadow_viewport is the per-face viewport (the
        // point cube resolution). Empty / null disables the point cube pass.
        std::shared_ptr<erhe::graphics::Texture>                           point_cube_texture{};
        const std::vector<std::unique_ptr<erhe::graphics::Render_pass>>*   point_cube_render_passes{nullptr};
        erhe::math::Viewport                                               point_shadow_viewport{};
        // The tint maps of the cubes (as tint_texture): color attachments 1
        // and 2 of point_cube_render_passes.
        std::shared_ptr<erhe::graphics::Texture>                           point_cube_tint_texture{};
        std::shared_ptr<erhe::graphics::Texture>                           point_cube_tint_depth_texture{};

        // Draw-list path (doc/erhe/draw_list_renderer.md R4/R4a):
        // when non-null, casters are drawn from the scene's persistent shadow
        // draw lists (restricted to draw_list_layers; an EMPTY span selects
        // every layer) instead of re-bucketing mesh_spans, the frustum-fit
        // bounds are the ones the prepare phase gathered from the registered
        // objects into this frame's slot (Draw_list_scene::
        // prepare_shadow_bounds, read back by get_shadow_bounds with the
        // device's frame index) instead of mesh_spans, and each pass culls
        // the entries against its light frustum (Q6). mesh_spans is not read
        // on this path.
        // Depth-only / distance / cube sub-variants are selected per pass
        // exactly as for the bucket path.
        Draw_list_scene*                                                   draw_list_scene{nullptr};
        std::span<const erhe::scene::Layer_id>                             draw_list_layers{};
        // The casters the passes draw and fit to (doc/erhe/draw_list_renderer.md).
        erhe::Item_filter                                                  caster_filter{shadow_caster_filter};
        // Draw-list path, level of detail selection
        // (doc/plans/lod_gpu_selection.md section 4): the lod_key of the
        // color view that samples these shadow maps (Lod_view::lod_key; the
        // editor: the scene view's serial id). Not 0: every pass's culling
        // view gets a Lod_view from its light (a spot light's cone, a point
        // light's cube face, a directional pass's fitted orthographic
        // projection, in the map's viewport) naming that sampling view, and
        // its casters take the finest level of the sampling views whose
        // frustum holds them, else the light's own selection. 0: the passes
        // draw the template range.
        uint64_t                                                           lod_sampling_view_key{0};
        // Filled per pass by the draw-list path when non-null; cleared first.
        Shadow_draw_statistics*                                            draw_statistics{nullptr};
        // Draw-list path: the contents the maps hold from earlier frames
        // (Shadow_map_cache); passes whose inputs are unchanged are not
        // drawn. Null: every pass draws.
        Shadow_map_cache*                                                  map_cache{nullptr};
        // What fit() derived from the casters for each light, kept between
        // frames (Shadow_fit_cache, reused while the light's view origin and
        // the prepared caster extents are unchanged). Null: computed every
        // frame.
        Shadow_fit_cache*                                                  fit_cache{nullptr};

        // Unlit (KHR_materials_unlit) primitives are backdrop geometry (sky
        // domes, emissive decals), not occluders: skip them when bucketing
        // casters, and leave meshes made entirely of them out of the frustum
        // fit's caster bounds. The draw-list path applies the same rule from
        // Draw_list_scene::set_exclude_unlit_from_shadows(), which is what
        // makes its cached shadow lists match this flag.
        bool                                                               exclude_unlit_casters{false};
        // Bucket path prepared in the prepare phase (prepare()): when
        // non-null and draw_list_scene is null, the casters are drawn from
        // this snapshot (the pass's depth / distance / cube variant bits are
        // ORed into its keys per pass) and mesh_spans is not read for them.
        // Null and no draw_list_scene: render() prepares mesh_spans itself
        // (the one-call path of library callers on one thread).
        const Render_bucket_snapshot*                                      casters{nullptr};
        // The frustum fit's caster / receiver bounds and caster vertex
        // extents gathered in the prepare phase (Draw_list_scene::
        // get_shadow_bounds of the frame). When null they come from
        // draw_list_scene when it is set, else from mesh_spans.
        const Shadow_bounds*                                               shadow_bounds{nullptr};
        // Casters outside the shadow lists (doc/erhe/shadows.md "Extra shadow
        // casters"): fit() adds their bounds to the casters, draw() draws them
        // in the depth technique's 2D layers and cube faces. Null: none.
        IShadow_extra_casters*                                             extra_casters{nullptr};
    };

    // The inputs of preparing the bucket path's casters.
    class Prepare_parameters
    {
    public:
        std::span<const std::span<const std::shared_ptr<erhe::scene::Mesh>>> mesh_spans;
        // The set the records' material slots resolve in; the shadow pass
        // binds the same set (Render_parameters::material_source).
        const Material_set*                                                material_source{nullptr};
        // See Render_parameters::exclude_unlit_casters.
        bool                                                               exclude_unlit_casters{false};
        // See Render_parameters::caster_filter.
        erhe::Item_filter                                                  caster_filter{shadow_caster_filter};
        // enabled: the passes draw tint maps (Render_parameters::tint_texture
        // or point_cube_tint_texture is set).
        Shadow_tint                                                        shadow_tint{Shadow_tint::disabled};
    };

    // Prepare phase (main thread): buckets the casters of mesh_spans
    // (parameters.caster_filter, opaque primitives, optimized variant, unlit
    // primitives left out when asked) with no pass variant bits and writes
    // their records and draw commands into out. Mutates nothing of this
    // renderer.
    void prepare(const Prepare_parameters& parameters, Render_bucket_snapshot& out) const;

    // The culling view of each pass of one fit() (draw-list path,
    // Draw_list_scene::add_cull_view()), indexed by 2D shadow index and by
    // cube pass index; empty on the bucket path. Kept by the caller from
    // fit() to draw(), reassigned (capacity kept) by every fit().
    class Cull_views
    {
    public:
        std::vector<Cull_view> views_2d;
        std::vector<Cull_view> views_cube;
        // The views of the recent fits, by frame (a ring; capacity kept):
        // the pass layout the GPU count readback of a frame drawn with
        // GPU-generated commands is mapped with, frames in flight later
        // (Shadow_draw_statistics). Per caller, since every caller fits its
        // own passes.
        class Fitted_frame
        {
        public:
            uint64_t               frame_index{0};
            bool                   valid      {false};
            std::vector<Cull_view> views_2d;
            std::vector<Cull_view> views_cube;
        };
        std::array<Fitted_frame, 8> fitted_frames;
    };

    // Render phase, outside any render pass: the light projections of the
    // passes (the frustum fit, Light_projections::apply(), into
    // parameters.light_projections) and, on the draw-list path, every
    // pass's culling view added to draw_list_scene's view set, into
    // cull_views. The draw-list path calls it before the frame's culling
    // classification (Draw_list_scene::classify_frame_cull_views(); the
    // editor: Shadow_render_node's pre-execute hook, doc/plans/culling.md
    // phase 6a), so the views classify with every other view of the frame.
    void fit (const Render_parameters& parameters, Cull_views& cull_views);
    // Render phase, after fit() of the same parameters (and, on the
    // draw-list path, after the frame's classification): the shadow passes.
    void draw(const Render_parameters& parameters, const Cull_views& cull_views);
    // Render phase, between the frame's classification and draw() of the same
    // parameters (draw-list path): adds to batch the missing render pipelines
    // draw() binds (doc/erhe/draw_list_renderer.md "One pipeline batch per
    // frame"). The passes the shadow map cache keeps are requested too.
    void request_pipelines(const Render_parameters& parameters, const Cull_views& cull_views, Render_pipeline_batch& batch);
    // fit() and draw() back to back: the bucket path's one-call form
    // (parameters.draw_list_scene null, verified).
    auto render(const Render_parameters& parameters) -> bool;

    // The light buffer the shadow passes write; its write_view() writes a
    // view's light array and cluster lists after fit() (render phase).
    [[nodiscard]] auto get_light_buffer() -> Light_buffer& { return m_light_buffer; }

    // Init-time prewarm. Drives both:
    //   Phase 1: shader-module compile (glslang -> SPIR-V ->
    //            vkCreateShaderModule) for each unique depth-only variant
    //            the scene's meshes would produce at runtime. Uses
    //            bucket_primitives with accept_all_variant_signatures (same
    //            as render()), so the variant set matches exactly what the
    //            runtime shadow path will request -- including custom
    //            vertex formats from imported meshes.
    //   Phase 2: per-render-pass VkPipeline construction
    //            (vkCreateGraphicsPipelines). Skipped when render_passes
    //            is empty (e.g. orchestrator runs before any
    //            Shadow_render_node has been created).
    //
    // mesh_spans is the same shape Forward_renderer takes; orchestrator
    // typically passes the scene_root's content + controller layers.
    void prewarm_pipelines(
        std::span<const std::unique_ptr<erhe::graphics::Render_pass>>            render_passes,
        const std::vector<std::span<const std::shared_ptr<erhe::scene::Mesh>>>&  mesh_spans,
        Shadow_cull_mode                                                         cull_mode,
        // enabled: also the tint casters' variants of mesh_spans (all three
        // techniques) and their pipelines for render_passes.
        Shadow_tint                                                              shadow_tint,
        Shadow_occluder_keys                                                     occluder_keys
    );

private:
    // The pipeline selections of one 2D pass or cube face: the occluders and, with tint maps, the tint casters.
    class Pass_selections;
    // A selection request_pipelines() handed over this frame, with its render pass's format.
    class Requested_selection;
    [[nodiscard]] auto get_2d_pass_selections  (const Render_parameters& parameters, const erhe::scene::Light_snapshot& light, std::size_t shadow_index) -> Pass_selections;
    [[nodiscard]] auto get_cube_face_selections(const Render_parameters& parameters, std::size_t pass_index) -> Pass_selections;
    // The faces of a point light's cube that draw nothing (bit per face; draw-list path, after the classification).
    [[nodiscard]] auto get_empty_cube_faces(
        const Render_parameters& parameters,
        const Cull_views&        cull_views,
        std::size_t              point_shadow_index,
        const glm::vec3&         light_position,
        std::size_t              light_slot,
        uint64_t                 frame_index
    ) const -> uint8_t;

    // Draws prepared casters into the pass the caller opened, used by both
    // the 2D (directional / spot) per-light pass and the per-face point-light
    // cube pass. The caller sets up the encoder (bind group, viewport /
    // scissor, depth bias, material / joint / light / camera / control
    // buffers, texture heap) and opens the render pass; this selects the
    // variant by ORing boolean_mask_force_enable (VARIANT_DEPTH_ONLY
    // [+ VARIANT_SHADOW_DISTANCE], or VARIANT_SHADOW_CUBE) into each prepared
    // key, and the color attachment policy via color_blend. Reads no Mesh.
    void draw_shadow_casters(
        erhe::graphics::Command_buffer&          command_buffer,
        erhe::graphics::Render_command_encoder&  encoder,
        erhe::graphics::Base_render_pipeline&    base_pipeline,
        const erhe::graphics::Render_pass&       render_pass,
        const erhe::graphics::Color_blend_state* color_blend,
        const erhe::graphics::Color_blend_attachments* color_blend_attachments,
        const Render_bucket_snapshot&            casters,
        Shadow_caster_class                      caster_class,
        Shader_bool_mask                         boolean_mask_force_enable,
        Shadow_pass_winding                      winding = Shadow_pass_winding::as_pipeline
    );

    erhe::graphics::Device&                       m_graphics_device;
    Mesh_memory&                                  m_mesh_memory;
    Shader_variant_cache&                         m_shader_variant_cache;
    erhe::graphics::Fragment_outputs              m_empty_fragment_outputs;
    erhe::graphics::Bind_group_layout*            m_bind_group_layout{nullptr};
    // Declared before the pipelines: used in their rasterization state init.
    bool                                          m_y_flip{false};
    // Shadow caster pipelines, one per Shadow_cull_mode (indexed by its value).
    // m_pipelines_depth_clamp[] are the depth-clamp siblings, selected by
    // Shadow_frustum_fit_settings::depth_clamp for the directional passes
    // (spot passes always clip). Both built in the constructor;
    // only the pipeline for the active cull mode ever builds GPU pipelines.
    std::array<erhe::graphics::Base_render_pipeline, shadow_cull_mode_count> m_pipelines;
    std::array<erhe::graphics::Base_render_pipeline, shadow_cull_mode_count> m_pipelines_depth_clamp;
    // The tint casters' siblings of the two sets above: depth test, no
    // depth write.
    std::array<erhe::graphics::Base_render_pipeline, shadow_cull_mode_count> m_tint_pipelines;
    std::array<erhe::graphics::Base_render_pipeline, shadow_cull_mode_count> m_tint_pipelines_depth_clamp;


    erhe::graphics::Vertex_input_state            m_vertex_input;
    erhe::scene_renderer::Draw_indirect_buffer    m_draw_indirect_buffer;
    Joint_buffer                                  m_joint_buffer;
    Light_buffer                                  m_light_buffer;
    Camera_buffer                                 m_camera_buffer;
    Primitive_buffer                              m_primitive_buffer;
    // The casters render() prepares when it is handed none (the one-call
    // path) and the debug label of one bucket; cleared at use so the
    // capacity is kept.
    Render_bucket_snapshot                        m_immediate_casters;
    // request_pipelines() scratch (render thread).
    std::vector<Requested_selection>              m_requested_selections;
    std::string                                   m_bucket_label;
    // TODO Re-add per-cascade GPU timers; the cascade Render_pass objects
    // are owned by Shadow_render_node, so the timers should live there.
    // Bucket path (no draw_list_scene) per-render() caster / receiver world
    // AABB gather for the tight frustum fit; members (cleared each call) so
    // the vectors keep their capacity.
    std::vector<erhe::math::Aabb>                 m_caster_world_aabbs;
    std::vector<erhe::math::Aabb>                 m_receiver_world_aabbs;
    // Per-render() caster vertex rounding inputs (Caster_vertex_extent, one
    // per caster mesh), gathered with the bounds above.
    std::vector<Caster_vertex_extent>             m_caster_vertex_extents;
    // fit()'s extra caster bounds (Render_parameters::extra_casters), read by
    // the draw() after it, and the fit's caster / receiver bounds with them.
    std::vector<erhe::math::Aabb>                 m_extra_caster_world_aabbs;
    std::vector<erhe::math::Aabb>                 m_fit_caster_world_aabbs;
    std::vector<erhe::math::Aabb>                 m_fit_receiver_world_aabbs;
    // render()'s culling views (empty: the bucket path adds none).
    Cull_views                                    m_immediate_cull_views;
    bool                                          m_index_count_clamp_refusal_logged{false};
    // draw(): fills the entry and culled counts of statistics from the GPU
    // count readback (see Shadow_draw_statistics).
    void apply_gpu_counts(const Render_parameters& parameters, const Cull_views& cull_views, Shadow_draw_statistics& statistics);
};


} // namespace erhe::scene_renderer
