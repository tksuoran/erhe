#pragma once

#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_scene_renderer/draw_indirect_buffer.hpp"
#include "erhe_scene_renderer/caster_extents_identity.hpp"
#include "erhe_scene_renderer/cull_lanes.hpp"
#include "erhe_scene_renderer/draw_list.hpp"
#include "erhe_scene_renderer/draw_list_object.hpp"
#include "erhe_scene_renderer/joint_poses.hpp"
#include "erhe_scene_renderer/cull_classification.hpp"
#include "erhe_scene_renderer/material_set.hpp"
#include "erhe_scene_renderer/primitive_buffer.hpp"
#include "erhe_scene_renderer/pvs_page_streamer.hpp"
#include "erhe_scene_renderer/pvs_residency.hpp"
#include "erhe_scene_renderer/render_pipeline_batch.hpp"
#include "erhe_scene_renderer/shader_key.hpp"
#include "erhe_scene_renderer/shader_variant_resolution.hpp"

#include "erhe_graphics/indirect_count_draws.hpp"
#include "erhe_item/item.hpp"
#include "erhe_scene/lod.hpp"
#include "erhe_math/viewport.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace erhe::graphics {
    class Base_render_pipeline;
    class Buffer;
    class Color_blend_state;
    class Command_buffer;
    class Gpu_timer;
    class Render_command_encoder;
    class Render_pass;
    class Render_pipeline;
    class Shader_stages;
}

namespace erhe::scene {
    class Pvs_database;
}

namespace erhe::scene_renderer {

class Caster_vertex_extent;
class Draw_indirect_buffer;
class Cull_frame_registry;
class Gpu_cull_check;
class Gpu_occlusion_check;
class Gpu_cull_classifier;
class Mesh_memory;
class Primitive_buffer;
class Pvs_gpu_database;
class Shader_variant_cache;

// What selects the lists and the render pipelines of a color draw: Draw_color_parameters without
// the recording. A pass hands it over before the frame draws (Draw_list_scene::request_color_pipelines(),
// doc/erhe/draw_list_renderer.md "One pipeline batch per frame") and draws with the same object.
class Color_pipeline_selection
{
public:
    const erhe::graphics::Render_pass*      render_pass         {nullptr};
    erhe::graphics::Base_render_pipeline*   base_render_pipeline{nullptr};
    erhe::Item_filter                       filter              {};
    std::span<const erhe::scene::Layer_id>  layers              {};
    Draw_blending_selection                 blending            {Draw_blending_selection::opaque_only};
    // 0 for single view passes, N >= 2 for multiview (R19).
    uint16_t                                multiview_count     {0};
    // Not off: the lists draw with their OVERDRAW variants, which count into
    // the bound overdraw count buffer. A view property, not part of the
    // environment: the views of a scene count or not independently, without
    // invalidating each other's resolutions.
    Overdraw_count                          overdraw            {Overdraw_count::off};
    // Not none: the lists of shader_debug_layers draw with that SHADER_DEBUG
    // variant, the debug varyings of each list's vertex format added
    // (apply_shader_debug_varyings()); the lists of the other layers draw
    // their normal variant. A view property like overdraw. Lists are
    // partitioned by layer, so the mode applies per layer as the bucket
    // path's shader_debug_filter applies it per mesh (the editor: content).
    Shader_debug                            shader_debug        {Shader_debug::none};
    std::span<const erhe::scene::Layer_id>  shader_debug_layers {}; // empty: every layer
    // depth_only: every list draws its VARIANT_DEPTH_ONLY variant
    // (Color_sub_variant); overdraw and shader_debug must then be off / none.
    // The color blend state follows the list's blending class as always; a
    // depth-only pass's base pipeline carries its own (color writes
    // disabled), which takes precedence
    // (erhe::graphics::Base_render_pipeline::get_pipeline_for()).
    Color_sub_variant                       sub_variant         {Color_sub_variant::standard};
    // The pass-derived environment axes, identical for every color pass of a
    // scene in a frame (R18); shader_debug, overdraw and multiview_count stay
    // at their defaults (the members above carry them per pass).
    Color_pass_environment                  environment         {};
};

// What selects the lists and the render pipelines of a shadow draw (Color_pipeline_selection).
class Shadow_pipeline_selection
{
public:
    const erhe::graphics::Render_pass*             render_pass            {nullptr};
    erhe::graphics::Base_render_pipeline*          base_render_pipeline   {nullptr};
    const erhe::graphics::Color_blend_state*       color_blend            {nullptr};
    // Per color attachment overrides of color_blend, or null.
    const erhe::graphics::Color_blend_attachments* color_blend_attachments{nullptr};
    std::span<const erhe::scene::Layer_id>         layers                 {};
    // Also selects the lists: those of get_shadow_caster_class(sub_variant).
    Shadow_sub_variant                             sub_variant            {Shadow_sub_variant::depth_only};
    Shadow_pass_winding                            winding                {Shadow_pass_winding::as_pipeline};
};

// Everything draw_color() needs beyond what the lists carry (R6/R7/R8/R8a).
// Not the material set: that is this scene's own (R8a as amended), reached
// through get_material_set() by the pass that binds it.
// GPU buffers are the caller's (Forward_renderer); the caller has already
// done its per-pass camera / light / material / joint / texture-heap
// update + bind sequence.
class Draw_color_parameters
{
public:
    erhe::graphics::Render_command_encoder& render_encoder;
    // render_pass and base_render_pipeline are set.
    Color_pipeline_selection                selection;
    Primitive_buffer&                       primitive_buffer;
    Draw_indirect_buffer&                   draw_indirect_buffer;
    Primitive_interface_settings            primitive_settings  {};
    // The culling view of this pass (Draw_list_scene::add_cull_view() of
    // the view frustum's inward-facing world-space planes,
    // erhe::math::extract_frustum_planes()): entries whose world AABB lies
    // fully outside one of its planes are not drawn. Skinned entries are
    // never culled (their bounds follow the joints, not the transform hook).
    // Cull_view::none: no culling (multiview passes). The view was added
    // before the frame's classification (classify_frame_cull_views());
    // draw_color() verifies it is classified.
    Cull_view                               cull_view           {Cull_view::none};
    // The pass's selection in the frame's GPU command generation
    // (Draw_list_scene::add_color_command_selection(), which the caller made
    // with this pass's cull_view, filter, layers, blending and
    // primitive_buffer; verified). When the frame generated commands for it,
    // draw_color() draws them with the count draw instead of writing
    // commands on the CPU. none: CPU-written commands.
    Command_selection_id                    command_selection   {Command_selection_id::none};
    std::string_view                        debug_label         {};
    // The frame being drawn: the published slot frame_index %
    // frames_in_flight is read (Draw_list_scene::publish).
    uint64_t                                frame_index         {0};
};

class Draw_shadow_parameters
{
public:
    erhe::graphics::Render_command_encoder& render_encoder;
    // render_pass, base_render_pipeline and color_blend are set.
    Shadow_pipeline_selection               selection;
    Primitive_buffer&                       primitive_buffer;
    Draw_indirect_buffer&                   draw_indirect_buffer;
    erhe::Item_filter                       filter              {};
    // The culling view of this pass: Draw_list_scene::add_cull_view() of
    // the planes of its light frustum (one cube face for a point light),
    // same convention and same per-entry test as
    // Draw_color_parameters::cull_view. The caller leaves out the planes its
    // pipeline does not clip at (the depth planes of a depth-clamped
    // directional pass). Cull_view::none: no culling.
    Cull_view                               cull_view           {Cull_view::none};
    std::string_view                        debug_label         {};
    // The frame being drawn (Draw_color_parameters::frame_index).
    uint64_t                                frame_index         {0};
};

// One raster pass of one face of the potentially visible set bake
// (Draw_list_scene::draw_pvs_face(), doc/plans/pvs.md "Bake" 4): the
// frame's published opaque and alpha-tested color lists, drawn with the
// sub-variant's VARIANT_PVS_* shader into the caller's layered buffer
// (bound at pvs_layered_buffer_binding_point with the rest of the pass's
// scene bindings: camera, materials). Only the entries of the static set
// are drawn: those passing filter whose published PVS column is tracked
// (Draw_list::pvs_columns; the bake sets its column table as the scene's
// database for its duration). GPU buffers are the caller's.
class Draw_pvs_face_parameters
{
public:
    erhe::graphics::Render_command_encoder& render_encoder;
    // A render pass with no color attachment, sized to the face.
    const erhe::graphics::Render_pass*      render_pass         {nullptr};
    // No color writes, no depth test or write; its cull mode is that of a
    // single-sided primitive, which the lists' double_sided /
    // negative_determinant adjust per list (as the color passes do).
    erhe::graphics::Base_render_pipeline&   base_render_pipeline;
    Primitive_buffer&                       primitive_buffer;
    Draw_indirect_buffer&                   draw_indirect_buffer;
    erhe::Item_filter                       filter              {};
    std::span<const erhe::scene::Layer_id>  layers              {};
    Pvs_sub_variant                         sub_variant         {Pvs_sub_variant::depth};
    // The face's frustum, registered with add_cull_view() before the
    // frame's classification (Draw_color_parameters::cull_view).
    Cull_view                               cull_view           {Cull_view::none};
    // The frame being drawn (Draw_color_parameters::frame_index).
    uint64_t                                frame_index         {0};
};

// One view's raster occlusion test inside the view's render pass
// (Draw_list_scene::draw_occlusion(), doc/plans/occlusion_culling.md): drawn
// after the view's opaque and alpha-tested color passes, so the depth
// attachment holds the frame's final opaque depth.
class Draw_occlusion_parameters
{
public:
    erhe::graphics::Render_command_encoder& render_encoder;
    const erhe::graphics::Render_pass*      render_pass    {nullptr};
    erhe::math::Viewport                    viewport       {0, 0, 0, 0};
    // Per view of the render pass (view_count: 1, or the views of a
    // multiview render pass, at most
    // Gpu_cull_classifier::occlusion_max_view_count; all views share
    // cull_view): its clip_from_world, as its color passes rasterize with it
    // (Draw_list_renderer::get_color_clip_from_world()), and its camera,
    // homogeneous (Draw_list_renderer::get_color_view_eye()): (position, 1)
    // for a perspective view, (the camera's +Z axis, 0) for an orthographic
    // one; each view draws the faces of each box toward its camera.
    std::array<glm::mat4, 2>                clip_from_world{glm::mat4{1.0f}, glm::mat4{1.0f}};
    std::array<glm::vec4, 2>                eye            {glm::vec4{0.0f, 0.0f, 0.0f, 1.0f}, glm::vec4{0.0f, 0.0f, 0.0f, 1.0f}};
    std::size_t                             view_count     {1};
    // The view's culling view, registered for the frame with
    // add_occlusion_view() (verified).
    Cull_view                               cull_view      {Cull_view::none};
    uint64_t                                frame_index    {0};
};

// The occlusion test's counts of one occlusion view of a retired frame
// (Draw_list_scene::get_retired_occlusion_counts()): entries the pass
// rasterized, those of them no fragment marked (occluded), and the color
// entries the classification marked visible without a test (no bounds, a
// box reaching the near plane, outside the frustum).
class Retired_occlusion_counts
{
public:
    uint64_t frame_index{0};
    uint32_t tested     {0};
    uint32_t occluded   {0};
    uint32_t untested   {0};
    // Entries the classification of that frame removed from the view
    // because the frame before it found them occluded (one frame of lag).
    uint32_t culled     {0};
};

// The potentially visible set rule's counts of one culling view of the
// frame being rendered (Draw_list_scene::get_cull_view_pvs_counts(),
// doc/plans/pvs.md "Runtime consumption"): the entries the rule tested
// (inside the frustum, with bounds and a tracked column) and those it
// culled. Both classification paths decide the same bits (the
// classification check compares them), so the counts are the CPU lanes'.
class Pvs_view_counts
{
public:
    uint32_t tested{0};
    uint32_t culled{0};
};

// One view of the PVS page streaming (Pvs_streaming_status::views): its key
// (Draw_list_scene::register_pvs_view()), the frame it last registered in,
// its page box, whether it is active (registered in the last two frames),
// the stored pages within the stream radius of its box and how many of them
// are resident, and whether every stored page its box touches is resident
// (the PVS rule can cull for the view).
class Pvs_streaming_view_status
{
public:
    uint64_t     view_key      {0};
    uint64_t     last_frame    {0};
    Pvs_page_box pages         {};
    bool         active        {false};
    uint32_t     wanted_pages  {0};
    uint32_t     resident_pages{0};
    bool         box_resident  {false};
};

// The PVS page streaming of a Draw_list_scene (doc/plans/pvs.md "Residency
// and streaming"; Draw_list_scene::get_pvs_streaming_status(), main thread).
class Pvs_streaming_status
{
public:
    // A residency exists (a database is set).
    bool                                   active               {false};
    Pvs_streaming_settings                 settings             {};
    uint64_t                               generation           {0};
    uint32_t                               page_count           {0};
    uint32_t                               stored_pages         {0};
    uint32_t                               words_per_page       {0};
    uint32_t                               capacity             {0};
    uint32_t                               resident_pages       {0};
    // The most pages resident at once since the residency was made.
    uint32_t                               max_resident_pages   {0};
    // capacity * words_per_page * 4: the resident slots' bytes (GPU and the
    // CPU lanes' copy each).
    std::size_t                            slot_bytes           {0};
    // Since the residency was made: pages placed (each one upload) and
    // pages evicted; and those of the last publish (frame last_frame_index).
    uint64_t                               uploads              {0};
    uint64_t                               evictions            {0};
    uint64_t                               last_frame_index     {0};
    uint32_t                               last_frame_uploads   {0};
    uint32_t                               last_frame_evictions {0};
    uint32_t                               max_uploads_per_frame{0};
    // Requests not yet handed to the worker, whether a read is in flight
    // (requested, or read and waiting for its slot: placement_pending, the
    // frames in flight after an eviction), uploads queued for the render
    // phase, pages whose read failed.
    std::size_t                            pending_requests     {0};
    bool                                   read_in_flight       {false};
    bool                                   placement_pending    {false};
    std::size_t                            queued_uploads       {0};
    uint32_t                               failed_pages         {0};
    // Render phase counters (since the residency was made): uploads
    // written into slots; the check of every PVS view's query cells (each
    // cell's page table slot must hold that page): view-frames that failed
    // it and the entries they culled (both 0 is the gate).
    uint64_t                               applied_uploads      {0};
    uint64_t                               nonresident_views    {0};
    uint64_t                               nonresident_culled   {0};
    std::vector<Pvs_streaming_view_status> views;
};

// One occluded entry of an occlusion check view.
class Occlusion_check_entry
{
public:
    uint32_t    list_index {0};
    uint32_t    entry_index{0}; // in its list
    std::string name       {}; // the entry's mesh's node, when it is still registered
};

// The occlusion test of one view of the checked frame
// (Draw_list_scene::poll_occlusion_check()).
class Occlusion_view_check
{
public:
    uint32_t                           view                {0};
    Gpu_command_key                    key                 {};
    // Color entries with bounds inside the view's frustum (the CPU masks of
    // the frame), and the counts of the GPU words (Retired_occlusion_counts).
    uint32_t                           bounded_in_frustum  {0};
    uint32_t                           tested              {0};
    uint32_t                           visible             {0}; // tested and marked
    uint32_t                           occluded            {0};
    uint32_t                           untested            {0};
    // Entries the frame's classification removed from the view because the
    // previous frame found them occluded (Retired_occlusion_counts::culled).
    uint32_t                           culled              {0};
    // Bounded entries inside the frustum whose box (not grown) intersects
    // or crosses the near plane, and those of them not marked visible: a
    // defect when nonzero (they are marked without a test).
    uint32_t                           near_plane          {0};
    uint32_t                           near_plane_occluded {0};
    std::vector<Occlusion_check_entry> first_occluded;
};

class Occlusion_check
{
public:
    uint64_t                          frame_index{0};
    uint32_t                          entry_count{0}; // all published lists
    uint32_t                          view_count {0}; // the frame's culling views
    std::vector<Occlusion_view_check> views;
};

// What the shadow passes of one frame draw, for the GPU command generation
// (doc/plans/culling.md phase 6, Draw_list_scene::set_shadow_command_selection):
// the layer selection and Primitive_buffer every draw_shadow() of the frame
// passes (the buffer's record capacity is the chunk size both the job table
// and the draws cut the lists with); each shadow view carries its own caster
// filter (Cull_view_tests::caster_filter).
class Shadow_command_selection
{
public:
    // EMPTY selects every layer (Draw_shadow_parameters::layers).
    std::span<const erhe::scene::Layer_id> layers          {};
    const Primitive_buffer*                primitive_buffer{nullptr};
};

// What one color pass of a frame draws, for the GPU command generation
// (doc/plans/culling.md "Open", the color passes item,
// Draw_list_scene::add_color_command_selection()): the pass's culling view,
// filter, layer selection, blending selection and Primitive_buffer (its
// record capacity is the chunk size the job table and the draws cut the
// lists with), and the caller's identity of the pass for its retired counts.
class Color_command_selection
{
public:
    Cull_view                              cull_view       {Cull_view::none};
    erhe::Item_filter                      filter          {};
    // EMPTY selects every layer (Draw_color_parameters::layers).
    std::span<const erhe::scene::Layer_id> layers          {};
    Draw_blending_selection                blending        {Draw_blending_selection::opaque_only};
    const Primitive_buffer*                primitive_buffer{nullptr};
    Gpu_command_key                        key             {};
};

// The GPU command generation's counts of one color selection of a retired
// frame (Draw_list_scene::get_retired_gpu_color_counts()): entries drawn,
// entries passing the filter (culled = filtered - drawn) and the drawn
// entries per level of detail.
class Retired_gpu_color_counts
{
public:
    uint64_t         frame_index{0};
    uint32_t         drawn      {0};
    uint32_t         filtered   {0};
    // The drawn entries per level of detail (Draw_statistics::lod_counts).
    Lod_level_counts lod_counts {};
};

// The GPU command generation's counts of one shadow view over its jobs, read
// back from the count buffer: entries drawn, and entries passing the filter
// (culled = filtered - drawn).
class Gpu_shadow_view_counts
{
public:
    uint32_t drawn   {0};
    uint32_t filtered{0};
};

// The per-view counts of the newest retired frame with GPU-generated shadow
// commands (Draw_list_scene::get_retired_gpu_shadow_counts()), indexed by
// that frame's culling views.
class Retired_gpu_shadow_counts
{
public:
    uint64_t                                frame_index{0};
    std::span<const Gpu_shadow_view_counts> views      {};
};

// Which registered objects the shadow frustum fit reads
// (Draw_list_scene::prepare_shadow_bounds).
class Shadow_bounds_selection
{
public:
    // Layers to gather from; an EMPTY span selects every layer.
    std::span<const erhe::scene::Layer_id> layers       {};
    // Casters: objects passing this filter (the shadow pass filter) that
    // hold at least one shadow entry. Receivers: every visible, active
    // object of the layers.
    erhe::Item_filter                      caster_filter{shadow_caster_filter};
};

// What Shadow_renderer's frustum fit reads from the registered objects for
// one frame (Draw_list_scene::get_shadow_bounds): one world AABB per caster
// and per receiver, in object order, and the caster vertex rounding inputs,
// one per caster.
class Shadow_bounds
{
public:
    std::vector<erhe::math::Aabb>     caster_world_aabbs;
    std::vector<erhe::math::Aabb>     receiver_world_aabbs;
    std::vector<Caster_vertex_extent> caster_vertex_extents;
    // What caster_vertex_extents were gathered from: equal for two gathers
    // of the same scene state (m_shadow_bounds_serial) and selection, so
    // Light_projections::apply() can reuse what it derived from them
    // (Shadow_fit_cache). The skinned posed bounds rewritten in place by
    // every prepare change the AABBs only, never the extents.
    Caster_extents_identity           extents_identity{};
};

// What one Draw_list_scene is built from.
class Draw_list_scene_create_info
{
public:
    Mesh_memory*               mesh_memory         {nullptr};
    Shader_variant_cache*      shader_variant_cache{nullptr};
    // Defines the layout (stride + field offsets) of the per-entry primitive
    // records (Draw_list::primitive_records); it must be the same interface
    // the drawing Primitive_buffers were built with.
    const Primitive_interface* primitive_interface {nullptr};
    // 0 for single view passes, plus the XR view count when a multiview
    // headset session is active (R19): the view configurations the first
    // color draw of a list resolves together.
    std::span<const uint32_t>  multiview_view_counts{};
    // This draw list's own material slot space
    // (doc/erhe/draw_list_material_set.md D0, D3). Separate from the forward
    // set of the owning Scene_root, because these records are CACHED and
    // consumed on later frames, so their slots must be stable in a way the
    // bucket path's per-pass records never need.
    Material_set_create_info   material_set_create_info{};
    // Initial value of set_exclude_unlit_from_shadows(), so a new instance
    // classifies its first registrations with the caller's setting.
    bool                       exclude_unlit_from_shadows{false};
    // Initial value of set_shadow_tint().
    Shadow_tint                shadow_tint{Shadow_tint::disabled};
    // The device's GPU culling classifier (doc/plans/culling.md phase 5);
    // nullptr: the CPU path only, whatever publish() is asked for.
    Gpu_cull_classifier*       gpu_cull_classifier{nullptr};
    // Required: the frame's culling classification (doc/plans/culling.md
    // phase 6a). The scene registers with it at its first add_cull_view()
    // of each frame; Cull_frame_registry::classify_frame() classifies it.
    Cull_frame_registry*       cull_frame_registry{nullptr};
    // Returns, at each read task spawn, the executor the PVS page streamer's
    // reads run on, one task at a time (doc/plans/pvs.md "Residency and
    // streaming"); empty or a null result: the reads run inline.
    Pvs_page_read_executor     pvs_read_executor  {};
    // Returns the executor a draw's missing render pipelines are created on together
    // (doc/erhe/draw_list_renderer.md "First-draw pipelines"); empty or null: on the drawing thread.
    Pipeline_build_executor    pipeline_executor  {};
    // Render thread: a color walk or draw added or found pipelines of its lists (a walk runs on a change only).
    std::function<void()>      content_pipelines_callback{};
};

// One (entry, view) whose GPU classification bit differs from the CPU bit
// (Draw_list_scene::poll_cull_classification_check()).
class Cull_classification_mismatch
{
public:
    uint32_t entry_index{0};
    uint32_t view       {0};
    uint32_t cpu_bit    {0};
    uint32_t gpu_bit    {0};
};

class Cull_classification_list_check
{
public:
    uint32_t                                  list_index    {0};
    Draw_purpose                              purpose       {Draw_purpose::color};
    uint32_t                                  entry_count   {0};
    std::size_t                               mismatch_count{0};
    // The first few mismatches of the list.
    std::vector<Cull_classification_mismatch> mismatches;
};

// One GPU command generation job (one shadow view, one chunk of one shadow
// list) whose GPU-written count or commands differ from what the CPU writer
// produces from the same frame's CPU masks.
class Cull_command_job_mismatch
{
public:
    uint32_t job          {0};
    uint32_t view         {0};
    uint32_t list_index   {0};
    uint32_t chunk_begin  {0}; // first entry of the chunk in the list
    uint32_t cpu_count    {0};
    uint32_t gpu_count    {0};
    // Commands of the job (up to the smaller count) that differ.
    uint32_t command_mismatch_count{0};
};

// The drawn entries of one shadow view over its jobs: the CPU writer's count
// from the frame's CPU masks and the GPU-written count.
class Cull_command_view_check
{
public:
    uint32_t view     {0};
    uint32_t cpu_drawn{0};
    uint32_t gpu_drawn{0};
};

// One (LOD column, entry) whose level in the GPU level region differs from
// the CPU's (Cull_classification_check).
class Cull_lod_level_mismatch
{
public:
    uint32_t list_index {0};
    uint32_t entry_index{0}; // in the list
    uint32_t column     {0};
    uint32_t cpu_level  {0};
    uint32_t gpu_level  {0};
};

// The comparison of the GPU masks against the CPU masks of one frame, and of
// the frame's GPU-generated shadow commands (doc/plans/culling.md phase 6)
// against the commands the CPU writer produces from the CPU masks.
class Cull_classification_check
{
public:
    uint64_t                                    frame_index            {0};
    uint32_t                                    entry_count            {0}; // all published lists
    uint32_t                                    view_count             {0}; // views the CPU classified
    uint32_t                                    dispatch_count         {0}; // 1, or 0 for a frame without entries
    std::size_t                                 mismatch_count         {0};
    // The (entry, view) bits the frame's occlusion consumption removed
    // (doc/plans/occlusion_culling.md): the comparison adds them back to the
    // GPU masks (the CPU lanes have no occlusion term); a removed bit the CPU
    // did not set is a mismatch.
    std::size_t                                 occlusion_culled_count {0};
    // The (entry, view) bits the frame's PVS rule removed (doc/plans/pvs.md
    // "Runtime consumption"), counted on both paths: the CPU lanes' bits and
    // the GPU's culled words; a bit the two disagree on is a mismatch (in
    // the list's mismatch_count, and pvs_mismatch_count).
    std::size_t                                 pvs_culled_cpu_count   {0};
    std::size_t                                 pvs_culled_gpu_count   {0};
    std::size_t                                 pvs_mismatch_count     {0};
    // Gpu_timer last result of the frame's dispatch, nanoseconds: the
    // latest completed measurement, not necessarily that of the checked
    // frame.
    uint64_t                                    gpu_time_ns            {0};
    std::vector<Cull_classification_list_check> lists;
    // GPU command generation: the frame's jobs (0 when it generated none),
    // the jobs whose count or commands differ, the first few of them, the
    // per shadow view drawn counts and the compaction's Gpu_timer last result.
    uint32_t                                    job_count              {0};
    uint32_t                                    color_job_count        {0}; // of job_count, the color selections' jobs
    uint32_t                                    command_count          {0}; // commands the CPU writer produces over all jobs
    std::size_t                                 command_mismatch_count {0};
    std::vector<Cull_command_job_mismatch>      command_mismatches;
    std::vector<Cull_command_view_check>        command_views;
    uint64_t                                    command_gpu_time_ns    {0};
    // Level of detail selection (doc/plans/lod_gpu_selection.md section 3):
    // the frame's LOD columns, the (column, entry) levels compared between
    // the CPU level words and the GPU level region (every column, every
    // entry; an entry of a list without CPU words expects 0), those that
    // differ (also counted in their list's mismatch_count), the first few
    // of them, and the GPU region's size in bytes.
    uint32_t                                    lod_column_count       {0};
    std::size_t                                 lod_level_count        {0};
    std::size_t                                 lod_coarse_count       {0}; // of lod_level_count, GPU levels above 0
    std::size_t                                 lod_mismatch_count     {0};
    std::vector<Cull_lod_level_mismatch>        lod_mismatches;
    std::size_t                                 lod_region_bytes       {0};
    // The check's frame restarted the level of detail hysteresis on both
    // paths (every frame with LOD columns a check records, in both
    // Lod_cpu_selection modes; doc/erhe/draw_list_renderer.md R1c
    // "Hysteresis"): frame_index is the restart point.
    bool                                        lod_hysteresis_reset   {false};
};

enum class Cull_classification_check_state : uint8_t
{
    idle,     // nothing requested
    pending,  // requested, or recorded and in flight
    complete  // the result is ready (poll_cull_classification_check() returns it once)
};

// Diagnostic capture of the CPU level region of one frame
// (Draw_list_scene::request_lod_level_capture()): the frame's columns with
// their views' selection inputs, and per entry of the captured object its
// box, max_axis_scale, lod_word and per column the selected level.
class Lod_level_capture_column
{
public:
    uint32_t          column           {lod_column_none};
    uint32_t          view             {0};
    uint32_t          previous_column  {lod_column_none}; // the matched column of the frame before (hysteresis), none: fresh
    Lod_view          lod_view         {};
    // A shadow column (doc/plans/lod_gpu_selection.md section 4): its
    // purpose, the color columns of its sampling views (bit c: column c),
    // the entries its pass draws whose level changed since the frame
    // before and whether the column counts as changed
    // (get_lod_column_change()).
    Draw_purpose      purpose          {Draw_purpose::color};
    uint32_t          color_column_mask{0};
    uint32_t          changed_entries  {0};
    Lod_column_change change           {Lod_column_change::none};
};

// A shadow view of a captured frame without a LOD column because a
// sampling view has none (Lod_shadow_mode::template_range).
class Lod_level_capture_template_view
{
public:
    uint32_t view    {0};
    uint64_t lod_key {0};
};

class Lod_level_capture_entry
{
public:
    uint32_t              list_index          {0};
    uint32_t              entry_index         {0};
    uint32_t              global_entry_index  {0}; // the lists back to back (the GPU level region's entry)
    uint32_t              object_index        {0}; // Draw_list_object_id::index of the captured object
    Draw_purpose          purpose             {Draw_purpose::color};
    uint16_t              mesh_primitive_index{0};
    glm::vec3             center              {0.0f};
    glm::vec3             extent              {0.0f};
    float                 max_axis_scale      {0.0f};
    uint32_t              lod_table_index     {lod_table_index_none};
    uint32_t              lod_word            {0};
    std::vector<uint32_t> levels; // per column of Lod_level_capture::columns
};

class Lod_level_capture
{
public:
    uint64_t                              frame_index          {0};
    bool                                  active               {false};
    Lod_frame_settings                    settings             {};
    uint32_t                              column_overflow_count{0}; // views past the column limits in the frame
    // Hysteresis (doc/plans/lod_gpu_selection.md section 6), counted over
    // the scene's classified frames up to the captured one: frames with
    // LOD columns of which no column had a previous column (a restart), and
    // frames in which some column matched a previous column at another
    // index (a view added or removed before it).
    std::size_t                           history_restart_count{0};
    std::size_t                           history_shift_count  {0};
    // Where the frame's CPU consumers read the levels (settings.cpu_selection
    // as published; doc/erhe/draw_list_renderer.md R1c "CPU level source").
    // levels_from_gpu (an on_demand frame without CPU lanes): the levels and
    // the shadow columns' changes below are the GPU's for frame_index, read
    // back once that frame completed (the capture completes then);
    // retired_frame_index names the newest completed frame whose GPU levels
    // the captured frame's CPU consumers read (has_retired_frame false:
    // none yet).
    bool                                  levels_from_gpu      {false};
    bool                                  has_retired_frame    {false};
    uint64_t                              retired_frame_index  {0};
    std::vector<Lod_level_capture_column>        columns;
    std::vector<Lod_level_capture_template_view> template_views;
    std::vector<Lod_level_capture_entry>         entries;
};

// Persistent, incrementally maintained rendering-side representation of a
// scene: registered objects classified into draw lists once, reused every
// frame (doc/erhe/draw_list_renderer.md).
// One instance per Scene_root, owned like m_physics_world / m_raytrace_scene.
//
// Threading (doc/erhe/draw_list_renderer.md section 9.3): register / unregister /
// flush_pending / prepare_shadow_bounds / publish are main-thread only
// (flush_pending, prepare_shadow_bounds and publish in the prepare phase);
// draw_color / draw_shadow / has_drawable_entries / get_shadow_bounds run on
// the render thread in the render phase (erhe::utility::Thread_roles).
// Scene-side hooks that may run on worker threads use the enqueue_* API;
// flush_pending() applies the queue.
//
// The draw lists the prepare phase maintains are its own working copy; the
// render phase reads only the copy publish() made for its frame, one per
// frame in flight, so the prepare phase of one frame never writes what the
// render phase of another frame reads.
//
// Empty draw lists are kept (a list whose last entry was unregistered stays
// in place with zero entries and is reused when a matching primitive
// registers again); draw skips them. This keeps unregister O(entries of the
// object) and draw list indices stable (R11, P2).
class Draw_list_resolution_counts
{
public:
    std::size_t held    {0}; // resolutions holding a cache entry
    std::size_t stand_in{0}; // of them, drawing their generic shader
};

class Draw_list_scene final : public IShader_variant_listener
{
public:
    explicit Draw_list_scene(const Draw_list_scene_create_info& create_info);
    ~Draw_list_scene() noexcept override;

    Draw_list_scene(const Draw_list_scene&)            = delete;
    Draw_list_scene& operator=(const Draw_list_scene&) = delete;

    // This draw list's own material slot space (D0). A cached record's
    // material_index is an index into THIS set and no other.
    [[nodiscard]] auto get_material_set()       -> Material_set&       { return m_material_set; }
    [[nodiscard]] auto get_material_set() const -> const Material_set& { return m_material_set; }

    // --- Main-thread API -------------------------------------------------
    // Registers a mesh: classifies every renderable primitive into the draw
    // lists it belongs to (creating lists on demand) and returns the handle.
    // Registering an already-registered mesh re-registers it.
    auto register_object  (const Draw_list_object_create_info& create_info) -> Draw_list_object_id;
    void unregister_object(Draw_list_object_id id);
    void unregister_object(const erhe::scene::Mesh* mesh);
    // Unregister + register from the stored create info (R12). Returns the
    // new id (the object gets a new generation, possibly a new index).
    auto reregister_object(Draw_list_object_id id) -> Draw_list_object_id;
    // Material reassignment (R4, doc/erhe/draw_list_material_set.md D11).
    // Enqueued by Scene_root::on_mesh_material_changed. At flush time it takes
    // the cheap path when the object's entries still classify into exactly the
    // lists they are already in - rewriting only their slot fields - and falls
    // back to a full re-register when they do not.
    void enqueue_material_update(const std::shared_ptr<erhe::scene::Mesh>& mesh);
    // Mirror the mesh Item_flags word into every entry of the object (R12a).
    void set_object_flags (Draw_list_object_id id, uint64_t item_flag_bits);
    void set_object_flags (const erhe::scene::Mesh* mesh, uint64_t item_flag_bits);
    // Drop and recreate all draw lists from the stored object records (R1a).
    void rebuild_all      ();
    // Whether unlit (KHR_materials_unlit) primitives are kept out of the
    // shadow draw lists. Shadow membership is baked into the cached entries,
    // so changing this rebuilds every list at the next flush_pending();
    // setting the current value is a no-op. Main thread (owner thread),
    // called from the change sites of the application setting. Initial
    // value: Draw_list_scene_create_info::exclude_unlit_from_shadows.
    void set_exclude_unlit_from_shadows(bool value);
    [[nodiscard]] auto get_exclude_unlit_from_shadows() const -> bool { return m_exclude_unlit_from_shadows; }
    // Whether the shadow lists hold tint casters (get_shadow_caster_class(),
    // doc/erhe/shadows.md "Transparent shadows"). Rebuilds every list at the
    // next flush_pending(), as set_exclude_unlit_from_shadows().
    void set_shadow_tint(Shadow_tint value);
    [[nodiscard]] auto get_shadow_tint() const -> Shadow_tint { return m_shadow_tint; }
    // Whether a published shadow list of the frame holds a tint caster
    // (render phase).
    [[nodiscard]] auto has_shadow_tint_casters(uint64_t frame_index) const -> bool;

    [[nodiscard]] auto find_object    (const erhe::scene::Mesh* mesh) const -> Draw_list_object_id;
    // The Lod record the mesh's entries were (or will be) registered with: the
    // last one enqueue_set_lod() applied, the default record when none.
    [[nodiscard]] auto get_mesh_lod   (const erhe::scene::Mesh* mesh) const -> erhe::scene::Lod_data;
    [[nodiscard]] auto get_object     (Draw_list_object_id id) const -> const Draw_list_object*;
    [[nodiscard]] auto get_draw_lists () const -> const std::vector<Draw_list>&;
    [[nodiscard]] auto get_object_count() const -> std::size_t;
    [[nodiscard]] auto get_entry_count () const -> std::size_t;
    [[nodiscard]] auto describe        () const -> std::string;

    // --- Any-thread API (hooks): only enqueue; applied by flush_pending() ---
    void enqueue_register  (const Draw_list_object_create_info& create_info);
    void enqueue_unregister(const std::shared_ptr<erhe::scene::Mesh>& mesh);
    void enqueue_reregister(const std::shared_ptr<erhe::scene::Mesh>& mesh);
    void enqueue_set_flags (const std::shared_ptr<erhe::scene::Mesh>& mesh, uint64_t item_flag_bits);
    // The mesh node's world transform changed (Mesh::handle_transform_update
    // hook). Applied in flush_pending(): the object's records get the new
    // world_from_node / normal_transform once per frame, however many
    // updates the node saw (dedup by Node_transforms::world_from_node_serial).
    void enqueue_transform_update(const std::shared_ptr<erhe::scene::Mesh>& mesh);
    // A per-primitive upload value that does not affect draw list identity
    // changed (Mesh_primitive::lightmap_uv_scale_offset): rewrite the object's
    // records in flush_pending() without re-classification.
    void enqueue_refresh   (const std::shared_ptr<erhe::scene::Mesh>& mesh);
    // A primitive of the mesh grew its bounds in place (the live
    // mesh-component drag; Scene_host::on_mesh_bounds_changed): rewrite the
    // object's entry AABBs and node extent in flush_pending(), nothing else.
    void enqueue_bounds_update(const std::shared_ptr<erhe::scene::Mesh>& mesh);
    // The mesh's effective `Lod` record changed (Scene_host::on_mesh_lod_changed,
    // doc/erhe/draw_list_renderer.md "Level of detail"). Applied in
    // flush_pending(): the record is kept per mesh until the mesh is
    // unregistered (enqueue_unregister), and a registered object whose forced
    // level moved is re-registered, which is where its entries take the level's
    // index range.
    void enqueue_set_lod   (const std::shared_ptr<erhe::scene::Mesh>& mesh, const erhe::scene::Lod_data& lod);
    // Main thread, prepare phase, once per frame before any draw. The caller (Scene_root)
    // holds its item_host_mutex around this call so registration never reads
    // a Buffer_mesh that a worker is replacing.
    void flush_pending     ();
    // Main thread, prepare phase, once per frame after flush_pending() and
    // after the frame's joint poses were captured (Joint_poses::capture
    // assigns each skin's Skin_data::joint_buffer_index): first rewrites the
    // joint slot fields of the skinned objects whose skin moved to another
    // slot, then copies every draw list whose change serial moved since the
    // slot frame_index % frames_in_flight last published it into that slot.
    // A frame in which nothing changed copies nothing; a change is copied
    // into each slot once. The caller holds item_host_mutex, as for
    // flush_pending() (the joint slot rewrite reads the meshes).
    // classification is the frame's culling classification setting
    // (doc/plans/culling.md phase 5), recorded in the slot for the render
    // phase. gpu, when the create info's Gpu_cull_classifier is supported,
    // also writes into the slot's GPU bounds buffer the bounds of the lists
    // whose slot copy changed or moved since the slot's last write (a frame
    // in which nothing changed writes nothing), for the render phase's
    // compute classification; refused (logged once), the slot records cpu.
    // joint_poses: the frame's captured poses (Joint_poses::capture(), the
    // skins' Skin_data::joint_buffer_index assigned), which the frame's
    // shadow passes draw the skinned objects with; a skinned object whose
    // poses differ from the last publish's is a change
    // (Draw_list_content_changes::skinned_changed_bounds).
    // occlusion: the frame's occlusion culling setting
    // (doc/plans/occlusion_culling.md), recorded in the slot; on takes effect
    // only with the effective classification gpu and a Gpu_cull_classifier
    // that supports the occlusion test (refused, logged once: the slot
    // records off).
    // pvs: the frame's PVS culling setting (doc/plans/pvs.md "Runtime
    // consumption"), recorded in the slot with the database set by
    // set_pvs_database(); on takes effect only while that database is
    // ready (absent or stale: the slot records off).
    // lod: the frame's level of detail settings
    // (doc/plans/lod_gpu_selection.md), recorded in the slot; the frame's
    // lod_header is active when the selection is on and some registered
    // entry has a chain. The slot copies the level table when it changed
    // since the slot's copy (and, gpu, its GPU copy).
    void publish(
        uint64_t                    frame_index,
        std::size_t                 frames_in_flight,
        Cull_classification         classification,
        Occlusion_culling           occlusion,
        Pvs_culling                 pvs,
        const Lod_frame_settings&   lod,
        std::span<const Joint_pose> joint_poses
    );
    // The classification the last publish() recorded (main thread).
    [[nodiscard]] auto get_cull_classification() const -> Cull_classification { return m_published_cull_classification; }
    // The occlusion culling the last publish() recorded (main thread).
    [[nodiscard]] auto get_occlusion_culling() const -> Occlusion_culling { return m_published_occlusion_culling; }
    // The PVS culling the last publish() recorded (main thread).
    [[nodiscard]] auto get_pvs_culling() const -> Pvs_culling { return m_published_pvs_culling; }

    // --- Level of detail (doc/plans/lod_gpu_selection.md section 3) ---
    // The level table (main thread, working copy): per chain of the
    // registered entries, level_count rows of uvec4 (index_count,
    // first_index, floatBitsToUint(error), 0), level 0 first;
    // Draw_list_entry::lod_table_index names a chain's first row. A chain is
    // shared by every entry that draws the same index ranges (one row block
    // per distinct block of rows, reference counted by the entries); the
    // rows of a released block stay until a block of the same length reuses
    // them.
    [[nodiscard]] auto get_lod_table() const -> std::span<const glm::uvec4> { return m_lod_table_rows; }
    // Moves whenever a row block is written (the slots copy the table then).
    [[nodiscard]] auto get_lod_table_serial() const -> uint64_t { return m_lod_table_serial; }
    // Registered entries with a chain (lod_table_index != none).
    [[nodiscard]] auto get_lod_chain_entry_count() const -> std::size_t { return m_lod_chain_entry_count; }
    // The Lod_frame_settings the last publish() recorded and whether its
    // lod_header was active (main thread).
    [[nodiscard]] auto get_lod_frame_settings() const -> const Lod_frame_settings& { return m_published_lod_settings; }
    [[nodiscard]] auto is_lod_active() const -> bool { return m_published_lod_active; }
    // Diagnostics: level table copies publish() wrote to the slots' GPU
    // level table buffers (a frame in which the table did not change adds
    // none).
    [[nodiscard]] auto get_gpu_lod_table_write_count() const -> std::size_t { return m_gpu_lod_table_write_count; }
    // The scene's change serial (a list's serial is the value at its last
    // change).
    [[nodiscard]] auto get_draw_list_serial() const -> uint64_t { return m_draw_list_serial; }

    // --- Potentially visible sets (doc/plans/pvs.md "Runtime consumption") ---
    // The database the classification reads (null: none). Main thread,
    // prepare phase: looks up the column of every registered entry once
    // (Pvs_database::find_column() of the mesh's glTF uid and the entry's
    // mesh_primitive_index; later registrations look theirs up at
    // registration), changes the lists that hold an entry whose column
    // changed (the next publish copies them and their GPU columns) and
    // applies the staleness rule to every tracked entry.
    void set_pvs_database(std::shared_ptr<const erhe::scene::Pvs_database> database);
    // Any thread: set_pvs_database() at the next flush_pending(), in the
    // order of the other queued operations.
    void enqueue_set_pvs_database(std::shared_ptr<const erhe::scene::Pvs_database> database);
    [[nodiscard]] auto get_pvs_database() const -> const std::shared_ptr<const erhe::scene::Pvs_database>& { return m_pvs_database; }
    // The staleness rule (doc/plans/pvs.md D4): called (main thread,
    // prepare phase) when a tracked entry's world transform and bounds no
    // longer hash to its column's transform_hash (the transform, bounds and
    // refresh hooks, a registration), or when the last entry of a column is
    // unregistered and the flush registers none back. The owner marks the
    // database stale (the Draw_list_scene holds it const); the next publish
    // then records Pvs_culling::off. Called once per database.
    void set_pvs_stale_callback(std::function<void()> callback);
    // The glTF uid the database's columns name a mesh's entries by (empty:
    // untracked); without a function the mesh's own uid. Read at each
    // column lookup (registration, set_pvs_database()). Main thread.
    void set_pvs_identity_function(std::function<std::string_view(const erhe::scene::Mesh&)> function);
    // Main thread: the owner is going away (a scene close). Drops the
    // database, the stale callback and any queued set_pvs_database(), so the
    // unregistrations of the teardown see no database: entries leaving with
    // their scene are not removed baked entries.
    void detach_pvs_database();
    // --- PVS page streaming (doc/plans/pvs.md "Residency and streaming") ---
    // Main thread: the resident page capacity and the stream radius. A
    // change remakes the residency of the database (every page leaves the
    // resident set and streams in again). The editor calls it from the
    // settings' change sites and at a scene registration.
    void set_pvs_streaming_settings(const Pvs_streaming_settings& settings);
    [[nodiscard]] auto get_pvs_streaming_settings() const -> const Pvs_streaming_settings& { return m_pvs_streaming_settings; }
    // Main thread: the page streamer's read task as counts (zero before the first read).
    [[nodiscard]] auto get_pvs_page_streamer_counts() const -> Pvs_page_streamer_counts;
    // Main thread, prepare phase of frame_index: the residency policy's
    // change site, a color view's PVS query box registration (the box the
    // render phase gives add_cull_view() for the view). view_key names the
    // view across frames. The box's corner cells, clamped to the grid, give
    // the view's page box; when it differs from the view's previous one the
    // pages within the stream radius of it are requested (the views' requests
    // union). A no-op without a ready database.
    void register_pvs_view(uint64_t view_key, uint64_t frame_index, const glm::vec3& query_min, const glm::vec3& query_max);
    // Main thread: the streaming's state and statistics (out's views keep
    // their capacity).
    void get_pvs_streaming_status(Pvs_streaming_status& out) const;
    // Diagnostics: list bounds ranges publish() wrote to the slots' GPU
    // bounds buffers (a frame in which no list changed adds none).
    [[nodiscard]] auto get_gpu_bounds_write_count() const -> std::size_t { return m_gpu_bounds_write_count; }
    [[nodiscard]] auto get_pending_count() const -> std::size_t;

    // Number of registered-vs-observed negative-determinant mismatches seen
    // in flush_pending() (R10b diagnostics).
    [[nodiscard]] auto get_determinant_flip_count() const -> std::size_t { return m_determinant_flip_count; }

    // --- Drawing (render thread, render phase, inside the owning renderer's pass)
    // Draws every list matching layers / blending, filtering entries by
    // parameters.filter against their mirrored flag bits (R7a). Cached
    // resolutions are used (R20); a not-yet-resolved (view config,
    // sub-variant) resolves once, lazily. Returns what was drawn.
    // Both read the lists publish() published for parameters.frame_index and
    // verify that slot was published for that frame.
    auto draw_color (const Draw_color_parameters&  parameters) -> Draw_statistics;
    auto draw_shadow(const Draw_shadow_parameters& parameters) -> Draw_statistics;
    // Render phase, after the frame's classification and before its draws
    // (doc/erhe/draw_list_renderer.md "One pipeline batch per frame"): adds
    // to batch the missing render pipelines a draw with selection binds, as
    // draw_color() / draw_shadow() select them. Walks the lists only when the
    // published lists, the resolutions or the selection changed since the
    // frame before.
    void request_color_pipelines (const Color_pipeline_selection&  selection, uint64_t frame_index, Render_pipeline_batch& batch);
    void request_shadow_pipelines(const Shadow_pipeline_selection& selection, uint64_t frame_index, Render_pipeline_batch& batch);
    // Diagnostics: request_*_pipelines() calls that walked the lists.
    [[nodiscard]] auto get_pipeline_request_walk_count() const -> std::size_t { return m_pipeline_request_walk_count; }
    // One raster pass of a potentially visible set bake face (doc/plans/
    // pvs.md "Bake" 4; Draw_pvs_face_parameters). The entry index each
    // fragment writes is the frame-local entry index: the list's first entry
    // in the published lists back to back (the classifier's entry order)
    // plus the entry's index in its list; each chunk's records carry the
    // chunk's first entry index in their color.x (an exact float), and the
    // shader adds the record index (ERHE_PRIMITIVE_INDEX). Draws with the
    // CPU-written commands of the chunk_entries record layout
    // (supports_pvs_faces()).
    auto draw_pvs_face(const Draw_pvs_face_parameters& parameters) -> Draw_statistics;
    // Whether draw_pvs_face() can draw on this device: the records are named
    // by first_instance (erhe::graphics::Record_indexing::first_instance),
    // which the chunk_entries record layout needs.
    [[nodiscard]] auto supports_pvs_faces() const -> bool;
    // The column (Draw_list::pvs_columns) of every frame-local entry index
    // of the lists published for frame_index (render phase), the index the
    // faces of draw_pvs_face() write: out[i] for entry i, untracked_column
    // for an entry without one. out is cleared and filled; the potentially
    // visible set bake maps its read-back entry bits through it
    // (doc/plans/pvs.md "Bake" 6).
    void get_published_pvs_entry_columns(uint64_t frame_index, std::vector<uint32_t>& out) const;
    // Shared records (doc/erhe/draw_list_renderer.md "Record upload"): with
    // erhe::graphics::Record_indexing::first_instance, the first draw of a
    // frame that draws a chunk of a list (draw_shadow() for a shadow list,
    // draw_color() for a color list) uploads the records of every entry of
    // the chunk, and the later passes of the frame over that list bind the
    // same range, their commands naming the records by entry through
    // first_instance. The frame's first acquisition registers the scene with
    // its Cull_frame_registry, whose release_frame_records() (render phase,
    // after the frame's last draw-list pass) calls this to release every
    // range in the frame that acquired it; a new frame's first
    // add_cull_view() and first shared record verify the previous frame's
    // records were released.
    void release_frame_records(uint64_t frame_index);
    // Culling views (doc/erhe/draw_list_renderer.md Q6; render thread,
    // render phase, before the frame's classification): adds the
    // inward-facing world-space planes (at most 6) of one pass of
    // frame_index to the frame's view set and returns its view, for
    // Draw_color_parameters / Draw_shadow_parameters::cull_view. A view with
    // the same purpose and the same planes as one already in the set
    // returns that view; empty planes return Cull_view::none. The first call
    // for a new frame_index starts that frame's set (and registers the
    // scene with its Cull_frame_registry for the frame's classification).
    // Every view of a frame is added before classify_frame_cull_views()
    // classifies them all at once; adding a view after it is a defect
    // (verified). The editor adds them from the rendergraph nodes'
    // pre-execute hooks (doc/plans/culling.md phase 6a).
    // pvs_query_min / pvs_query_max: a color view's potentially visible set
    // query box (world space; doc/plans/pvs.md "Runtime consumption"), part
    // of the view's identity: two views share a view only with the same
    // box. The default (max < min) is a view without the PVS rule.
    // lod_view: the view's level of detail selection inputs
    // (doc/plans/lod_gpu_selection.md section 3), part of the identity as
    // well (bitwise: origin, projection scale, projection and key): equal
    // planes with another projection scale (a scene image capture or a
    // second viewport of another height from the same camera) select
    // other levels, so they are another view. None: a view without
    // selection, which draws the template range. A shadow view's
    // Lod_view::sampling_view_key (never 0, verified) is merged into the
    // view's sampling views when another caller shares the view; a color
    // view's is 0 (verified). caster_filter: a shadow view's casters
    // (Cull_view_tests::caster_filter), part of the identity; a color view
    // takes the default.
    [[nodiscard]] auto add_cull_view(
        uint64_t                       frame_index,
        Draw_purpose                   purpose,
        std::span<const glm::vec4>     planes,
        const glm::vec3&               pvs_query_min = glm::vec3{0.0f},
        const glm::vec3&               pvs_query_max = glm::vec3{-1.0f},
        const std::optional<Lod_view>& lod_view      = std::nullopt,
        const erhe::Item_filter&       caster_filter = shadow_caster_filter
    ) -> Cull_view;
    // The PVS rule's counts of a view of frame_index's set (render phase,
    // after the frame's classification): zero for a view without a query
    // box, in a frame published with Pvs_culling::off, and for
    // Cull_view::none.
    [[nodiscard]] auto get_cull_view_pvs_counts(uint64_t frame_index, Cull_view cull_view) const -> Pvs_view_counts;
    // The six views of one point light's shadow cube (doc/plans/culling.md
    // phases 2 and 3), element f for face f in the order +X -X +Y -Y +Z -Z
    // of a world-axis-aligned cube centered on range_sphere.center. An
    // entry is inside face f's view when its box reaches into the light's
    // range sphere and into the face's octant (the 90-degree pyramid
    // around the face axis, x >= |y| and x >= |z| for +X, relative to the
    // light). The six views are consecutive, so classification tests the
    // sphere once per entry for all six; a light with the same purpose and
    // bitwise the same sphere returns the views it already has. The radius
    // must be positive. lod_view: the light's level of detail selection
    // inputs (a shadow view's, doc/plans/lod_gpu_selection.md section 4),
    // part of the identity as for add_cull_view(); the six faces share one
    // LOD column. caster_filter: as for add_cull_view().
    [[nodiscard]] auto add_point_light_cull_views(
        uint64_t                       frame_index,
        Draw_purpose                   purpose,
        const Cull_sphere&             range_sphere,
        const std::optional<Lod_view>& lod_view      = std::nullopt,
        const erhe::Item_filter&       caster_filter = shadow_caster_filter
    ) -> std::array<Cull_view, 6>;
    // True when at least one entry of a published list of the view's
    // purpose has the view's bit set (inside the view, without bounds, or
    // skinned), from the survivor count the view's classification keeps;
    // verifies the frame was classified (classify_frame_cull_views()). A view
    // without survivors draws nothing whatever its pass's filter and layers,
    // so a pass can skip its draw setup (Shadow_renderer's empty cube
    // faces). True for Cull_view::none.
    [[nodiscard]] auto has_cull_view_survivors(uint64_t frame_index, Cull_view cull_view) -> bool;
    // The tests of a view of frame_index's set (render phase, after the
    // frame's classification); Cull_view::none returns a planes view
    // without planes, which keeps every box.
    [[nodiscard]] auto get_cull_view_tests(uint64_t frame_index, Cull_view cull_view) const -> Cull_view_tests;
    // What changed in the lists publish() published for frame_index since
    // the publish before it (render phase). The content serial is equal for
    // two publishes when no list changed between them (entries, records -
    // transforms included -, flags, membership). Every change that can
    // change what a shadow pass draws - an entry of a shadow list added,
    // removed, moved within its list (swap-remove) or its record transform
    // rewritten - adds the bounds the changed entries carried before and
    // after the change to changed_bounds (an entry without bounds as the
    // no-bounds sentinel, which every view keeps); a flags change adds the
    // entries' bounds with the old and new flags to flag_changed_bounds, so
    // the consumer tests only the changes its filter tells apart. A change
    // whose entries cannot be named this way (a rebuild of every list, or
    // more than 1024 boxes between two publishes) sets unbounded instead.
    // An entry whose old and new bounds both miss a culling view is culled
    // from that view before and after the change. Changes of other
    // publishes than the one before this one are not included: base_serial
    // names the content serial these changes start from.
    [[nodiscard]] auto get_published_content_changes(uint64_t frame_index) const -> Draw_list_content_changes;
    // GPU command generation of the shadow passes (doc/plans/culling.md
    // phase 6; render thread, render phase, with the frame's shadow views,
    // before its classification): what every draw_shadow() of frame_index
    // draws. When the frame's slot records Cull_classification::gpu, the
    // classification also records one compute pass that writes, per shadow
    // view of the frame and per chunk of each published shadow list the
    // selection's layers select, the chunk's commands (the entries passing
    // the view's mask bit and the filter, in entry order) and their count;
    // draw_shadow() with a culling view then draws them with
    // multi_draw_indexed_primitives_indirect_count() instead of writing
    // commands on the CPU, and verifies its filter, layers and chunk size are
    // the selection's. Such a draw makes no per-entry decision on the CPU: it
    // draws every chunk with the count draw and reports no entry or culled
    // count (Draw_statistics of the pass: draw lists and draw calls only);
    // the counts are read back per job when the frame retired
    // (get_retired_gpu_shadow_counts()). A frame without a selection writes
    // its shadow commands on the CPU. A second call in the same frame passes
    // the same selection (verified).
    void set_shadow_command_selection(uint64_t frame_index, const Shadow_command_selection& selection);
    // Whether draw_shadow() with a culling view draws GPU-generated commands
    // in frame_index (render thread, render phase, after the frame's
    // classification).
    [[nodiscard]] auto has_gpu_shadow_commands(uint64_t frame_index) const -> bool;
    // Prepares the GPU-generated commands of the shadow pass of cull_view
    // as erhe::graphics indirect count draws (render thread, render phase,
    // before the pass's render pass begins: records a compute encoder into
    // command_buffer). A no-op without GPU-generated shadow commands in
    // frame_index. The pass's draw_shadow() draws from this set.
    void prepare_gpu_shadow_pass(erhe::graphics::Command_buffer& command_buffer, Cull_view cull_view, uint64_t frame_index);
    // The GPU command generation's per-view counts of the newest frame whose
    // count readback this scene decoded (render thread, render phase): every
    // frame with GPU-generated shadow commands copies its count buffer to
    // host memory, and the classification of the frame that reuses its frame
    // slot (the frame retired, Device::acquire_frame_slot()) decodes it, so
    // the counts arrive frames-in-flight frames late. Null before the first
    // decoded frame.
    [[nodiscard]] auto get_retired_gpu_shadow_counts() const -> const Retired_gpu_shadow_counts*;
    // Render thread, render phase, with the frame's views (before its
    // classification): registers what one color pass draws, so that under
    // Cull_classification::gpu the frame's classification also generates
    // the pass's commands (one job per chunk of each published color list
    // the selection's blending and layers select, filtered by the selection's
    // filter) and prepares them, with every color selection of the frame, as
    // one Indirect_count_draw_set; draw_color() with the returned id then
    // draws them with the count draw. Returns none (the pass writes CPU
    // commands) for a pass without a culling view, in a frame without the
    // GPU path (its slot was published for the CPU classification, which a
    // device without draw indirect count always is) and for a pass
    // Draw_list_renderer::render() skips (has_drawable_entries() false: no
    // jobs reserve command space for it).
    [[nodiscard]] auto add_color_command_selection(uint64_t frame_index, const Color_command_selection& selection) -> Command_selection_id;
    // The counts of the selection named key in the newest frame whose count
    // readback this scene decoded (as get_retired_gpu_shadow_counts(), frames
    // in flight late); empty when that frame had no such selection.
    [[nodiscard]] auto get_retired_gpu_color_counts(const Gpu_command_key& key) const -> std::optional<Retired_gpu_color_counts>;
    // Raster occlusion test (doc/plans/occlusion_culling.md, doc/erhe/
    // draw_list_renderer.md Q6 "Occlusion test"; render thread, render
    // phase, with the frame's views, before its classification): makes the
    // color view cull_view of frame_index an occlusion view, whose
    // occlusion pass (draw_occlusion()) the caller draws in the view's
    // render pass. near_plane is the view's inward near plane (world space,
    // n.xyz + w): an entry is tested only when its grown box lies wholly
    // beyond it, so for the views of a multiview pass it is a plane beyond
    // every view's near plane wherever that view sees; key names the pass
    // and view for the retired counts. view_count is the number of views
    // the occlusion pass rasterizes (Draw_occlusion_parameters::view_count:
    // 1, or the views of a multiview render pass). Returns cull_view, or
    // none when the frame was not published for the GPU classification with
    // occlusion on, or the occlusion test has no stages for view_count (the
    // caller draws no occlusion pass then). A view registered twice (two
    // passes of one camera) keeps one bit; each key gets the view's counts.
    [[nodiscard]] auto add_occlusion_view(uint64_t frame_index, Cull_view cull_view, const glm::vec4& near_plane, const Gpu_command_key& key, std::size_t view_count) -> Cull_view;
    // Inside the view's render pass, after its last depth-writing color
    // pass: one indexed draw of the camera-facing faces of every entry's
    // box (Gpu_cull_classifier's occlusion pipeline, the slot's index
    // buffer), depth tested against the pass's depth, writing no depth and
    // no color; a fragment that passes sets the entry's bit of the view in
    // the slot's occlusion result words (atomic OR). The frame's
    // classification wrote the words the draw starts from; the next
    // frame's classification consumes them (doc/erhe/draw_list_renderer.md
    // Q6 "Occlusion culling").
    void draw_occlusion(const Draw_occlusion_parameters& parameters);
    // Render phase, before the frame's draws: adds to batch the pipeline
    // draw_occlusion() binds in render_pass for view_count views, when missing.
    void request_occlusion_pipeline(const erhe::graphics::Render_pass& render_pass, std::size_t view_count, uint64_t frame_index, Render_pipeline_batch& batch);
    // The occlusion counts of the view named key in the newest frame whose
    // occlusion words this scene decoded (the classification of the frame
    // that reuses its frame slot reads them from host memory, so frames in
    // flight late; only frames an occlusion check recorded are decoded,
    // see request_occlusion_check()); empty when that frame had no such
    // view or no frame was decoded yet.
    [[nodiscard]] auto get_retired_occlusion_counts(const Gpu_command_key& key) const -> std::optional<Retired_occlusion_counts>;
    // Render thread, render phase, after the frame's last pass and before
    // its submit (Cull_frame_registry::record_frame_end()): orders the
    // frame's occlusion word writes before the host reads them.
    void record_frame_end(uint64_t frame_index, erhe::graphics::Command_buffer& command_buffer);
    // Diagnostic (main thread): request_...() asks the next frame with
    // occlusion views to keep its CPU masks and entry identities;
    // poll_...() returns complete, filling out, once that frame's occlusion
    // words were decoded (a later frame reusing its slot), and is idle again
    // after that.
    void request_occlusion_check();
    [[nodiscard]] auto poll_occlusion_check(Occlusion_check& out) -> Cull_classification_check_state;
    // Level of detail selection (doc/plans/lod_gpu_selection.md; render
    // thread, render phase, after the frame's classification): the LOD
    // column of a view of frame_index's set, lod_column_none for a view
    // without one (no Lod_view, past the column limits, a frame whose
    // selection is not active) and for Cull_view::none.
    [[nodiscard]] auto get_cull_view_lod_column(uint64_t frame_index, Cull_view cull_view) const -> uint32_t;
    // The shadow mode of a view of frame_index's set (render phase, after
    // the frame's classification; doc/plans/lod_gpu_selection.md section
    // 4): select or template_range for a shadow view with a Lod_view in a
    // frame whose selection is active, none otherwise.
    [[nodiscard]] auto get_cull_view_lod_shadow_mode(uint64_t frame_index, Cull_view cull_view) const -> Lod_shadow_mode;
    // Whether the levels of a shadow view's LOD column changed since the
    // frame right before (render phase, after the frame's classification;
    // the shadow map cache's level test, section 4): compared over the
    // shadow entries with the matched previous column (hysteresis, section
    // 6); a column without one counts as changed. none for a view without
    // a column and for Cull_view::none; verifies a column is a shadow
    // view's.
    [[nodiscard]] auto get_lod_column_change(uint64_t frame_index, Cull_view cull_view) const -> Lod_column_change;
    // The level the CPU classification selected for entry entry_index of
    // published list list_index in the view's column (render phase, after
    // the frame's classification; source selected); empty for a view
    // without a column. In a frame whose CPU lanes did not run
    // (Lod_cpu_selection::on_demand): the level the GPU selected for the
    // entry in the newest completed frame, in that frame's column with the
    // view's lod_key (source retired); empty when no decoded frame has the
    // same entry layout and a column with that key.
    [[nodiscard]] auto get_lod_level(uint64_t frame_index, Cull_view cull_view, std::size_t list_index, std::size_t entry_index) const -> std::optional<Drawn_lod_level>;
    // The level a published color entry draws in a view (render phase,
    // after the frame's classification; doc/plans/lod_gpu_selection.md
    // section 5): the level the classification selected in the view's LOD
    // column, or for a view without a column (Cull_view::none included) the
    // level of the entry's template range (cull_lanes::
    // get_lod_template_level()). Verifies that entry names a color entry of
    // the frame's published lists that belongs to entry.object_index and
    // entry.mesh_primitive_index (find_published_color_entry() resolved it
    // for this frame).
    [[nodiscard]] auto get_published_entry_lod_level(uint64_t frame_index, Cull_view cull_view, const Draw_list_published_entry& entry) const -> Drawn_lod_level;
    // Main thread, prepare phase, after publish(frame_index): where the
    // color entry of mesh primitive primitive_index of mesh sits in the
    // lists published for frame_index; invalid (Draw_list_published_entry::
    // none) when the mesh is not registered or the primitive has no color
    // entry. Verifies that the slot was published for frame_index from the
    // current entry layout (no entry was added or removed since the publish).
    [[nodiscard]] auto find_published_color_entry(uint64_t frame_index, const erhe::scene::Mesh* mesh, std::size_t primitive_index) const -> Draw_list_published_entry;
    // Diagnostic (main thread): request_...() asks a classified frame to copy
    // the CPU levels of every column for the entries of objects (a new request
    // replaces an earlier one): the next frame, or with frame_index that frame
    // alone (a later frame drops the request); poll_...() returns complete,
    // filling out, once a frame copied them, and is idle again after that.
    void request_lod_level_capture(std::span<const Draw_list_object_id> objects, std::optional<uint64_t> frame_index);
    [[nodiscard]] auto poll_lod_level_capture(Lod_level_capture& out) -> Cull_classification_check_state;
    // The chunk size of draws through primitive_buffer (P3a): the job table
    // and draw_list_chunks() both cut the lists with it.
    [[nodiscard]] static auto get_records_per_chunk(const Primitive_buffer& primitive_buffer) -> std::size_t;
    // Render thread, render phase, outside any render pass, once per frame
    // after every view of the frame was added and before the first draw
    // (doc/plans/culling.md phase 6a): classifies every entry of every
    // published list against every view of the frame's set in one pass
    // (the CPU masks, one uint64_t mask bit per entry and view), and when
    // the frame's slot was published for the GPU classification records the
    // frame's one compute dispatch into command_buffer (phase 5).
    // Cull_frame_registry::classify_frame() calls it for every scene that
    // added views (the editor runs that as the rendergraph's pre-execute
    // callback). Does nothing when the frame added no view; verifies it
    // runs once per frame.
    void classify_frame_cull_views(uint64_t frame_index, erhe::graphics::Command_buffer& command_buffer);
    // Diagnostic comparison of the GPU masks against the CPU masks (main
    // thread): request_...() asks the render phase to read back the GPU
    // masks of the next frame classified on the GPU and to keep that
    // frame's CPU masks; poll_...() returns complete, filling out, once the
    // frame retired and the comparison ran, and is idle again after that.
    void request_cull_classification_check();
    [[nodiscard]] auto poll_cull_classification_check(Cull_classification_check& out) -> Cull_classification_check_state;
    // The shadow frustum fit's inputs from the registered objects, prepared
    // once per frame in the prepare phase (main thread, after
    // flush_pending()) into the frame-in-flight slot frame_index %
    // frames_in_flight, so the prepare phase of one frame never writes the
    // slot the render phase of another frame reads. Per object: the entries'
    // world AABB, or the posed bounds for a skinned object (its entries
    // carry none); per caster, the node's world transform and the node-space
    // extent kept on the object. Objects whose bounds are invalid contribute
    // nothing. The slot is gathered again only when the records changed since
    // it was last gathered (registration, flags, transform and bounds hooks)
    // or the selection differs; otherwise only the skinned objects' posed
    // bounds are rewritten.
    // Each caster filter has slots of its own: a frame may prepare one
    // selection per filter (the casters of the forms its views draw).
    void prepare_shadow_bounds(const Shadow_bounds_selection& selection, uint64_t frame_index, std::size_t frames_in_flight);
    // The slot prepare_shadow_bounds() filled for frame_index and
    // caster_filter (render thread, render phase). Verifies that the slot was
    // prepared for that frame.
    [[nodiscard]] auto get_shadow_bounds(uint64_t frame_index, const erhe::Item_filter& caster_filter) const -> const Shadow_bounds&;
    // Diagnostics: full gathers prepare_shadow_bounds() ran (a frame in
    // which nothing changed runs none).
    [[nodiscard]] auto get_shadow_bounds_gather_count() const -> std::size_t { return m_shadow_bounds_gather_count; }
    // True when at least one entry would be drawn for the selection: lets a
    // caller skip its per-pass prologue (buffer uploads / binds) entirely,
    // the way Forward_renderer::render() early-outs on empty mesh spans.
    [[nodiscard]] auto has_drawable_entries(
        uint64_t                               frame_index,
        Draw_purpose                           purpose,
        std::span<const erhe::scene::Layer_id> layers,
        Draw_blending_selection                blending,
        const erhe::Item_filter&               filter
    ) const -> bool;
    // The number of entries passing filter in the published lists of the
    // purpose on the selected layers: what a pass over them culls when its
    // view has no survivors (the statistics of a skipped pass).
    [[nodiscard]] auto get_filtered_entry_count(
        uint64_t                               frame_index,
        Draw_purpose                           purpose,
        std::span<const erhe::scene::Layer_id> layers,
        const erhe::Item_filter&               filter
    ) const -> std::size_t;

    // Byte stride of one record in Draw_list::primitive_records
    // (Primitive_interface::primitive_struct size).
    [[nodiscard]] auto get_primitive_record_stride() const -> std::size_t { return m_primitive_record_stride; }

    // The material GPU slot one entry's CACHED record was written with
    // (doc/erhe/draw_list_material_set.md V3). This is what a draw
    // resolves the material through, and it is not derivable from the mesh:
    // a stale record keeps naming a slot while the Mesh_primitive already
    // names a different material. The regression test for that class of bug
    // has to compare the record against this scene's Material_set, so it
    // needs to read it.
    [[nodiscard]] auto get_entry_material_index(const Draw_list_entry_location& location) const -> uint32_t;

    // Diagnostics: how many times the color environment changed (each change
    // re-resolves every color list) and how many lazy resolutions happened.
    [[nodiscard]] auto get_color_environment_change_count() const -> std::size_t;
    [[nodiscard]] auto get_lazy_resolution_count         () const -> std::size_t;
    // Where no render phase runs (the render phase owns the resolutions).
    [[nodiscard]] auto get_resolution_counts             () const -> Draw_list_resolution_counts;

    // Implements IShader_variant_listener; main thread at the frame boundary, where no render phase runs.
    void on_variants_changed(std::span<const Shader_variant_change> changes) override;
    [[nodiscard]] auto get_material_change_count         () const -> std::size_t { return m_material_change_count; }
    // Record maintenance counters: objects whose records were rewritten by
    // the transform hook / refresh hook / joint slot sync (publish).
    [[nodiscard]] auto get_transform_update_count        () const -> std::size_t { return m_transform_update_count; }
    [[nodiscard]] auto get_refresh_count                 () const -> std::size_t { return m_refresh_count; }
    [[nodiscard]] auto get_slot_sync_count               () const -> std::size_t { return m_slot_sync_count; }
    // Draw lists publish() copied into a frame slot, summed over all calls
    // (a frame in which nothing changed adds none).
    [[nodiscard]] auto get_published_list_copy_count     () const -> std::size_t { return m_published_list_copy_count; }

private:
    class Pending_op
    {
    public:
        enum class Kind : uint8_t { rebuild_all, register_, unregister, reregister, material_update, set_flags, transform, refresh, bounds, set_pvs_database, set_lod };
        Kind                                             kind        {Kind::register_};
        std::shared_ptr<erhe::scene::Mesh>               mesh        {};
        Draw_mobility                                    mobility    {Draw_mobility::dynamic};
        uint64_t                                         flag_bits   {0};
        std::shared_ptr<const erhe::scene::Pvs_database> pvs_database{};
        erhe::scene::Lod_data                            lod         {};
    };

    // One watched material's shader-variant identity and the change serial it
    // was derived at. check_material_changes() re-derives only where the
    // serial moved, so a frame in which no material changed costs one integer
    // compare per watched material.
    class Material_identity
    {
    public:
        uint64_t hash  {0};
        uint64_t serial{0};
    };

    // Defers a full rebuild to the next flush_pending(), ahead of that
    // flush's queued ops (D1d).
    void enqueue_rebuild_all();
    // Pending_op::Kind::set_lod: stores the record and re-registers the
    // object when its forced level moved; any other change of the effective
    // record rewrites the entries' lod_word (rewrite_lod_words()).
    void apply_lod(const std::shared_ptr<erhe::scene::Mesh>& mesh, const erhe::scene::Lod_data& lod);
    // The object's entries take lod_word from the mesh's current record
    // (each entry keeps its chain's level count): edits the lists (their
    // serial moves, so the next publish copies them and rewrites their GPU
    // bounds and templates) and records the object's bounds as a change
    // for the shadow passes it reaches.
    void rewrite_lod_words(uint32_t object_index);
    // The level table (get_lod_table()): the row block holding rows (an
    // existing block with the same rows gains a reference; else a released
    // block of the same length is reused or the table grows), and the
    // release of one reference of the block starting at first_row.
    [[nodiscard]] auto acquire_lod_table_block(std::span<const glm::uvec4> rows) -> uint32_t;
    void release_lod_table_block(uint32_t first_row);

    void assert_main_thread() const;
    static void assert_render_phase();
    auto allocate_object   () -> uint32_t;
    void release_object    (uint32_t object_index);
    // Classify all primitives of object into lists; fills object.locations.
    void add_entries       (uint32_t object_index);
    // Remove all entries of object from their lists; clears object.locations.
    void remove_entries    (uint32_t object_index);
    auto get_or_create_draw_list(const Draw_list_key& key) -> uint32_t;
    void remove_entry      (const Draw_list_entry_location& location);
    // The working copy of one list for writing: bumps its change serial, so
    // the next publish() copies it. Every mutation of a list's key, entries
    // or records goes through here.
    [[nodiscard]] auto edit_draw_list(uint32_t draw_list_index) -> Draw_list&;
    // --- Primitive records (doc/erhe/draw_list_performance_improvements.md) ---
    // For writing (through edit_draw_list()).
    [[nodiscard]] auto get_record(const Draw_list_entry_location& location) -> std::byte*;
    // Full record from the live mesh / node / primitive for one entry.
    void write_entry_record      (const Draw_list_object& object, const Draw_list_entry& entry, const Draw_list_key& key, std::byte* record) const;
    // world_from_node / normal_transform of every record of the object from
    // its node; records object.transform_serial.
    void write_object_transform  (uint32_t object_index);
    // material_index / skinning_factor / base_joint_index of every record of
    // the object from its material slots and its skin's joint slot; records
    // object.joint_slot.
    void write_object_gpu_slots  (uint32_t object_index);
    // Rewrite every record of the object (refresh hook).
    void refresh_object_records  (uint32_t object_index);
    // Transform hook application (dedup by node transform serial).
    void update_object_transform (uint32_t object_index);
    // publish(): the joint slot of a skinned object's skin changed since its
    // records were written -> rewrite that object's slot fields.
    void sync_joint_slots        ();
    // Resolution (R17): compile / look up the shader stages for a list.
    // R12 material-content edits: identity hash = Shader_key{}.derive(material,
    // nullptr, false).get_hash(), i.e. exactly the material-derived key
    // components. Watched per distinct registered material (use-counted);
    // check_material_changes() runs in flush_pending(), re-derives the hash of
    // a watched material only when its change serial moved, and re-registers
    // every object using a material whose hash changed.
    // Membership of this object's materials in this draw list's Material_set,
    // taken BEFORE any record write (R3, D1a). sync_object_materials applies
    // the DIFFERENCE between the object's previous and current material lists,
    // so a material shared between the two keeps a positive count throughout
    // and never loses its slot in between.
    void sync_object_materials   (uint32_t object_index);
    void release_object_materials(uint32_t object_index);
    // True when every entry of the object still classifies into the draw list
    // it already occupies, in which case the object's materials are re-synced
    // and only the slot fields of its existing records are rewritten. False
    // leaves the object untouched for the caller to re-register.
    //
    // It compares the WHOLE key, not the three fields a material can move
    // (blending, double_sided, primitive_key): a mis-predicted "unchanged" key
    // leaves an entry in the wrong draw list, which is a wrong pipeline rather
    // than a wrong slot, and recomputing the classification is what it would
    // cost to compare those three fields anyway.
    [[nodiscard]] auto try_material_slot_update(uint32_t object_index) -> bool;
    void check_material_changes  ();
    // --- Render phase (render thread) ---
    // The lists publish() published for frame_index; verifies the slot was
    // published for that frame.
    [[nodiscard]] auto get_published_draw_lists(uint64_t frame_index) const -> const std::vector<Draw_list>&;
    // The render phase's resolution cache entry of a list, reset when the
    // list at that index is a different list (identity) than last time.
    [[nodiscard]] auto get_resolutions(std::size_t draw_list_index, const Draw_list& draw_list) -> Draw_list_resolutions&;
    void resolve_color_list   (Draw_list_resolutions& resolutions, const Draw_list& draw_list); // all enumerated view configs
    auto resolve_color_stages (Draw_list_resolutions& resolutions, const Draw_list& draw_list, uint16_t multiview_count, Overdraw_count overdraw, Shader_debug shader_debug, Color_sub_variant sub_variant) -> Shader_variant_resolution;
    auto resolve_shadow_stages(Draw_list_resolutions& resolutions, const Draw_list& draw_list, Shadow_sub_variant sub_variant) -> Shader_variant_resolution;
    // The list a color / shadow draw draws at list_index, resolved; null stages: not drawn.
    auto select_color_list (const Color_pipeline_selection& selection, uint64_t frame_index, erhe::primitive::Blending_class blending, std::size_t list_index) -> Shader_variant_resolution;
    auto select_shadow_list(const Shadow_pipeline_selection& selection, uint64_t frame_index, std::size_t list_index) -> Shader_variant_resolution;
    [[nodiscard]] auto get_color_pipeline_arguments (const Color_pipeline_selection&  selection, const Draw_list_key& key, const erhe::graphics::Shader_stages& stages) const -> erhe::graphics::Render_pipeline_variant_arguments;
    [[nodiscard]] auto get_shadow_pipeline_arguments(const Shadow_pipeline_selection& selection, const Draw_list_key& key, const erhe::graphics::Shader_stages& stages) const -> erhe::graphics::Render_pipeline_variant_arguments;
    [[nodiscard]] auto get_occlusion_pipeline_arguments(const erhe::graphics::Render_pass& render_pass, std::size_t view_count) const -> erhe::graphics::Render_pipeline_variant_arguments;
    // Every pipeline a draw with selection binds that is missing, into batch.
    void add_color_pipelines (const Color_pipeline_selection&  selection, uint64_t frame_index, Render_pipeline_batch& batch);
    void add_shadow_pipelines(const Shadow_pipeline_selection& selection, uint64_t frame_index, Render_pipeline_batch& batch);
    // At a draw's first missing pipeline (one the frame's batch missed): every pipeline the draw misses, created together.
    void create_draw_pipelines(const erhe::graphics::Base_render_pipeline& base);
    // A draw's pipeline that failed to create is not tried again each frame (m_resolutions[list_index]).
    [[nodiscard]] auto is_failed_pipeline (std::size_t list_index, const erhe::graphics::Base_render_pipeline& base, const erhe::graphics::Shader_stages& shader_stages, uint64_t variant_key) const -> bool;
    void add_failed_pipeline(std::size_t list_index, const erhe::graphics::Base_render_pipeline& base, const erhe::graphics::Shader_stages& shader_stages, uint64_t variant_key);
    // Whether request_*_pipelines() walks for a selection of this hash (the gate of "One pipeline batch per frame").
    [[nodiscard]] auto begin_pipeline_request(uint64_t frame_index, uint64_t selection_hash, Pipeline_request_pass pass) -> bool;
    void end_pipeline_walk(uint64_t frame_index, Pipeline_request_pass pass);
    [[nodiscard]] auto begin_collect_request(uint64_t frame_index, uint64_t selection_hash) -> bool;
    void note_resolutions_changed() { ++m_resolution_serial; }
    auto resolve_pvs_stages   (Draw_list_resolutions& resolutions, const Draw_list& draw_list, Pvs_sub_variant sub_variant) -> Shader_variant_resolution;
    // A draw of a stand-in stamps its entry (doc/erhe/shader_variants.md "Build queue").
    void note_drawn           (const Shader_variant_resolution& resolution, uint64_t frame_index);
    void release_resolution   (Shader_variant_resolution& resolution);
    void release_color        (Draw_list_resolutions& resolutions);
    void release_resolutions  (Draw_list_resolutions& resolutions);
    void set_color_environment(const Color_pass_environment& environment);
    // Where a pass's draw commands come from (draw_list_chunks()).
    enum class Draw_command_source : uint8_t
    {
        cpu_written,  // Draw_indirect_buffer::update() per chunk
        gpu_generated // the frame's GPU command generation (chunk_entries only)
    };
    // The prepared count draws a pass draws its GPU-generated commands
    // from: the set, and the frame jobs it covers ([first_job, first_job +
    // job_count); job j of the frame is job j - first_job of the set).
    class Gpu_pass_draws
    {
    public:
        const erhe::graphics::Indirect_count_draw_set* set      {nullptr};
        uint32_t                                       first_job{0};
        uint32_t                                       job_count{0};
    };
    // draw_list_chunks() of a pass drawing GPU-generated commands: every
    // chunk with the count draw over its job (first_gpu_job + chunk).
    void draw_list_gpu_chunks(
        const Draw_list&                        draw_list,
        erhe::graphics::Render_command_encoder& render_encoder,
        erhe::graphics::Render_pipeline&        render_pipeline,
        Primitive_buffer&                       primitive_buffer,
        std::size_t                             draw_list_index,
        uint32_t                                first_gpu_job,
        const Gpu_pass_draws&                   pass_draws,
        uint64_t                                frame_index,
        Draw_statistics&                        statistics
    );
    // Whether an entry of the published list passes the filter and the view's CPU mask bit: the entries a
    // pass draws, whichever path writes its commands.
    [[nodiscard]] auto has_view_entries(
        const Draw_list&         draw_list,
        std::size_t              draw_list_index,
        Cull_view                cull_view,
        const erhe::Item_filter& filter
    ) const -> bool;
    // Draw one list in chunks of <= max primitives per multi-draw (P3a).
    // record_layout packed: the pass writes the passing entries' records;
    // chunk_entries: the chunk's shared records (shared_records()).
    void draw_list_chunks(
        const Draw_list&                         draw_list,
        erhe::graphics::Render_command_encoder&  render_encoder,
        erhe::graphics::Render_pipeline&         render_pipeline,
        Primitive_buffer&                        primitive_buffer,
        Draw_indirect_buffer&                    draw_indirect_buffer,
        const Primitive_interface_settings&      primitive_settings,
        const erhe::Item_filter&                 filter,
        std::size_t                              draw_list_index,
        Cull_view                                cull_view,
        Draw_record_layout                       record_layout,
        Draw_command_source                      command_source,
        // gpu_generated: the color selection whose jobs the pass draws, or
        // none for a shadow pass (the jobs of cull_view).
        Command_selection_id                     command_selection,
        uint64_t                                 frame_index,
        Draw_statistics&                         statistics
    );
    // The shared records of entries [begin, end) of the published list
    // draw_list_index (shadow or color), chunk begin / max per chunk:
    // uploaded by the frame's first call for the chunk, the same range
    // after it until release_frame_records(). Every pass of the frame over
    // one list binds the ranges of one Primitive_buffer (verified).
    [[nodiscard]] auto shared_records(
        const Draw_list&  draw_list,
        std::size_t       draw_list_index,
        std::size_t       begin,
        std::size_t       end,
        std::size_t       max_per_chunk,
        Primitive_buffer& primitive_buffer,
        uint64_t          frame_index
    ) -> const erhe::graphics::Ring_buffer_range&;
    // classify_frame_cull_views(): the CPU masks of every published list of
    // the frame against every view of the frame's set.
    void classify_cull_views();
    // Verifies cull_view belongs to frame_index and the frame's set was
    // classified (Cull_view::none passes).
    void verify_cull_view_classified(uint64_t frame_index, Cull_view cull_view) const;
    // --- GPU classification (draw_list_scene_gpu_cull.cpp) ---
    friend class Gpu_cull_classifier;
    class Draw_list_slot;
    // publish(): copies the working lists whose serial moved into the slot
    // and lays the lists out back to back (Draw_list_slot::entry_offsets).
    void copy_to_slot(Draw_list_slot& slot);
    // publish(): the GPU half of the slot (main thread, prepare phase).
    void publish_gpu_bounds(Draw_list_slot& slot);
    // publish(): the slot's GPU level table (doc/plans/lod_gpu_selection.md
    // section 3), written when the slot's copy changed since (gpu
    // publishes only).
    void publish_gpu_lod_table(Draw_list_slot& slot);
    // classify_frame_cull_views() of a frame whose slot asks for the GPU
    // path, after the CPU classification: records the frame's one dispatch
    // over every view of the set into one mask region (timed by
    // m_gpu_cull_timer) and, when a requested check records this frame, the
    // region's readback and the check's CPU half (the frame's CPU masks).
    void dispatch_gpu_cull_views(uint64_t frame_index, erhe::graphics::Command_buffer& command_buffer);
    // dispatch_gpu_cull_views(), after the classification dispatch, when the
    // frame has a shadow command selection or color command selections:
    // builds the frame's job table (the shadow views' jobs, then the color
    // selections'), records the compaction (timed by m_gpu_command_timer)
    // between its barriers, prepares the color jobs as the frame's color
    // count draw set and, for a check recording this frame, the count and
    // command readbacks and the CPU writer's expected counts and commands.
    void generate_gpu_commands(
        uint64_t                        frame_index,
        erhe::graphics::Command_buffer& command_buffer,
        const erhe::graphics::Buffer&   mask_buffer,
        std::size_t                     mask_byte_offset,
        std::size_t                     mask_byte_count,
        std::optional<uint64_t>         check_generation
    );
    // classify_frame_cull_views(): decodes the count readback of the frame
    // that last used frame_index's frame slot (retired) into
    // m_retired_gpu_shadow_counts and m_retired_gpu_color_counts and
    // releases it.
    void decode_retired_gpu_counts(uint64_t frame_index);
    // classify_frame_cull_views(): releases the occlusion slot of the frame
    // that last used frame_index's slot (retired); when an occlusion check
    // recorded that frame, first decodes its words into
    // m_retired_occlusion_counts and the check.
    void decode_retired_occlusion(uint64_t frame_index);
    // dispatch_gpu_cull_views(): the slot's occlusion buffer, grown to
    // hold the frame's two occlusion regions (created at the first dispatch,
    // bound by every dispatch).
    void prepare_occlusion_slot(
        uint64_t                        frame_index,
        std::size_t                     entry_count,
        std::size_t                     group_count,
        Occlusion_culling               occlusion,
        erhe::graphics::Command_buffer& command_buffer
    );
    // dispatch_gpu_cull_views() of a frame with occlusion views, a check
    // pending: the frame's CPU side of the check.
    void capture_occlusion_check(uint64_t frame_index);
    // Index of filter in the frame's job filter table (m_gpu_job_filters),
    // added when new.
    [[nodiscard]] auto get_gpu_job_filter_index(const erhe::Item_filter& filter) -> uint32_t;
    // generate_gpu_commands() of a check frame: the count and
    // command readbacks and what the CPU writer produces per job.
    void record_gpu_command_check(
        uint64_t                        frame_index,
        erhe::graphics::Command_buffer& command_buffer,
        uint64_t                        check_generation,
        uint32_t                        command_count,
        std::size_t                     command_bytes,
        std::size_t                     count_bytes
    );
    // Whether layer_id is in layers (an empty span selects every layer).
    [[nodiscard]] static auto is_layer_selected(std::span<const erhe::scene::Layer_id> layers, erhe::scene::Layer_id layer_id) -> bool;
    [[nodiscard]] static auto make_gpu_cull_check() -> std::shared_ptr<Gpu_cull_check>;
    [[nodiscard]] static auto make_gpu_occlusion_check() -> std::shared_ptr<Gpu_occlusion_check>;
    // Starts the view set of frame_index when it is a new frame.
    void begin_cull_frame(uint64_t frame_index);
    // Appends a view (no survivors yet) and returns it for the caller to fill.
    [[nodiscard]] auto append_cull_view(Draw_purpose purpose, Cull_view_kind kind) -> Cull_view_tests&;
    // The bounds the entries and the object carry, from the mesh's
    // primitives: at registration (add_entries) and on the bounds hook
    // (Pending_op::Kind::bounds). The transform hook rewrites the entries'
    // world AABB alone (write_object_transform): the node extent does not
    // move with the node.
    void write_object_bounds(uint32_t object_index);
    [[nodiscard]] auto get_entry_world_aabb(const Draw_list_object& object, const Draw_list_entry& entry, const erhe::math::Aabb& mesh_world_aabb) const -> erhe::math::Aabb;
    // --- Potentially visible sets (prepare phase) ---
    // The column of an entry of the object (untracked without a database).
    [[nodiscard]] auto find_pvs_column(const Draw_list_object& object, uint32_t mesh_primitive_index) const -> uint32_t;
    // The staleness rule for one object (doc/plans/pvs.md D4): when any of
    // its entries is tracked, compares the hash of the node's world
    // transform and world_aabb with the column's transform_hash.
    void check_pvs_object(const Draw_list_object& object, const erhe::math::Aabb& world_aabb);
    // A tracked entry was added or removed (the column's live entry count).
    void add_pvs_column_entry   (uint32_t column);
    void remove_pvs_column_entry(uint32_t column);
    // flush_pending(): a column whose last entry was removed and that no
    // entry took back is a removed baked entry.
    void check_pvs_dropped_columns();
    void report_pvs_stale(const char* reason);
    // PVS page streaming (draw_list_scene_pvs_streaming.cpp). Main thread:
    // remakes the residency (new generation) for m_pvs_database and the
    // settings; publish(): places a finished read, hands the worker the
    // next request and copies the page table into the slot; the GPU copy of
    // the slot's table (gpu publishes). Render phase: applies the uploads of
    // the frame and the frames before it into the resident slots.
    void rebuild_pvs_residency();
    void publish_pvs_residency(Draw_list_slot& slot, uint64_t frame_index, std::size_t frames_in_flight);
    void publish_gpu_pvs_page_table(Draw_list_slot& slot);
    void apply_pvs_uploads(uint64_t frame_index, erhe::graphics::Command_buffer& command_buffer);
    // The frame's resident pages for the CPU lanes (empty without slots).
    [[nodiscard]] auto get_pvs_resident_pages(const Draw_list_slot& slot) const -> cull_lanes::Pvs_resident_pages;
    // The residency check of one view's query cells (render phase): true
    // when every cell's page table slot holds that page.
    [[nodiscard]] auto check_pvs_query_cells(const cull_lanes::Pvs_query_cells& cells) const -> bool;

    // A skinned object in a shadow bounds slot: where its posed bounds sit
    // in the slot's vectors, rewritten by every prepare_shadow_bounds().
    class Shadow_bounds_skinned_object
    {
    public:
        static constexpr uint32_t none = UINT32_MAX;
        uint32_t object_index     {0};
        uint32_t caster_position  {none};
        uint32_t receiver_position{none};
        // Whether the posed bounds were valid at the gather: a change drops
        // or adds the object, which takes a full gather.
        bool     valid            {false};
    };
    class Shadow_bounds_slot
    {
    public:
        Shadow_bounds                            bounds;
        std::vector<Shadow_bounds_skinned_object> skinned_objects;
        // The selection and m_shadow_bounds_serial of the last full gather.
        std::vector<erhe::scene::Layer_id>       layers;
        erhe::Item_filter                        caster_filter{};
        uint64_t                                 serial       {0};
        // The frame the slot was last prepared for.
        uint64_t                                 frame_index  {0};
        bool                                     prepared     {false};
    };
    // Something the shadow bounds gather reads changed: object membership,
    // entries, flags, world AABBs, node extents or node transforms.
    void mark_shadow_bounds_changed() { ++m_shadow_bounds_serial; }
    // The slots of one caster filter, one per frame in flight, and the
    // extents identity of its last gather (Shadow_bounds::extents_identity).
    class Shadow_bounds_track
    {
    public:
        erhe::Item_filter                  caster_filter{};
        std::vector<Shadow_bounds_slot>    slots;
        uint64_t                           extents_bounds_serial{0};
        std::vector<erhe::scene::Layer_id> extents_layers;
        uint64_t                           extents_serial       {0};
    };
    // Draw_list_content_changes bookkeeping (prepare phase): whether any
    // entry of the object is in a shadow list; the bounds the object's
    // entries carry as a changed box; one changed box.
    [[nodiscard]] auto has_shadow_entries(const Draw_list_object& object) const -> bool;
    [[nodiscard]] auto has_shadow_entries(const Draw_list_object& object, Shadow_caster_class caster_class) const -> bool;
    void record_changed_object_bounds(const Draw_list_object& object);
    void record_changed_bounds(const erhe::math::Aabb& aabb);
    void record_flags_change(const Draw_list_object& object, uint64_t old_flag_bits, uint64_t new_flag_bits);
    void record_skinned_changed_bounds(const erhe::math::Aabb& aabb);
    // publish(): the skinned objects whose captured poses differ from the
    // ones they were last published with record their old and new posed
    // bounds; true when any did.
    [[nodiscard]] auto record_skinned_pose_changes(std::span<const Joint_pose> joint_poses) -> bool;
    // False (and the changes unbounded) once the boxes of the changes
    // since the last publish reach their limit.
    [[nodiscard]] auto reserve_changed_box() -> bool;
    void gather_shadow_bounds        (const Shadow_bounds_selection& selection, Shadow_bounds_track& track, Shadow_bounds_slot& slot);
    // Rewrites the skinned objects' posed bounds in the slot; false when an
    // object's bounds became valid or invalid (the caller gathers again).
    [[nodiscard]] auto update_skinned_shadow_bounds(Shadow_bounds_slot& slot) const -> bool;

    // The draw lists published for one frame in flight: parallel to
    // m_draw_lists (same indices), each the copy of the working list as of
    // its serial.
    class Draw_list_slot
    {
    public:
        std::vector<Draw_list> lists;
        // m_draw_list_serial as of the slot's last publish: equal means no
        // list changed since, and the publish compares nothing.
        uint64_t               serial     {0};
        // The frame the slot was last published for.
        uint64_t               frame_index{0};
        bool                   published  {false};
        // The culling classification publish() recorded for the frame.
        Cull_classification    classification{Cull_classification::cpu};
        // The occlusion culling publish() recorded (on only with gpu).
        Occlusion_culling      occlusion     {Occlusion_culling::off};
        // The PVS culling publish() recorded (on only with a ready
        // database) and that database (null when off), which the frame's
        // classification reads (doc/plans/pvs.md "Runtime consumption").
        Pvs_culling                                      pvs{Pvs_culling::off};
        std::shared_ptr<const erhe::scene::Pvs_database> pvs_database;
        // The frame's PVS residency (doc/plans/pvs.md "Residency and
        // streaming"): its generation (0: none) with its database and
        // capacity, and the frame's page table (per page its slot),
        // copied from the residency when its serial moved; and the GPU copy
        // of the table (gpu publishes only, written like gpu_bounds).
        uint64_t                                         pvs_generation      {0};
        std::shared_ptr<const erhe::scene::Pvs_database> pvs_residency_database;
        uint32_t                                         pvs_capacity        {0};
        uint64_t                                         pvs_table_serial    {0};
        std::vector<uint32_t>                            pvs_page_table;
        std::unique_ptr<erhe::graphics::Buffer>          gpu_pvs_page_table;
        std::size_t                                      gpu_pvs_page_table_capacity{0};
        uint64_t                                         gpu_pvs_table_generation{0};
        uint64_t                                         gpu_pvs_table_serial{0};
        // m_entry_layout_serial at the publish: equal for two frames whose
        // lists hold the same entries at the same positions (the occlusion
        // bits of one describe the entries of the other).
        uint64_t               entry_layout_serial{0};
        // m_flag_serial at the publish: equal when no entry's flag bits changed between the two.
        uint64_t               flag_serial        {0};
        // The changes since the previous publish (Draw_list_content_changes):
        // m_draw_list_serial at that publish, and the accumulated
        // m_changed_bounds / m_changes_unbounded.
        uint64_t               change_base_serial{0};
        bool                   changes_unbounded {false};
        Draw_list_bounds       changed_bounds;
        Draw_list_bounds       flag_changed_bounds;
        Draw_list_bounds       skinned_changed_bounds;
        std::vector<uint64_t>  flag_changed_old_bits;
        std::vector<uint64_t>  flag_changed_new_bits;
        // Per list: its first entry in the lists back to back (the GPU
        // bounds and mask layout); and the entries of all lists.
        std::vector<uint32_t>  entry_offsets;
        uint32_t               entry_count{0};
        // The slot's GPU bounds (gpu publishes only): the lists back to back
        // (Gpu_cull_classifier::bounds_bytes_per_entry per entry), host
        // visible, written by the prepare phase of the slot's frames only.
        // The slot's previous frame retired before its prepare phase
        // (Device::acquire_frame_slot() waits for frame - frames in flight),
        // so a write never races the GPU, and one buffer per slot keeps
        // every unchanged list's range: a publish writes the lists whose
        // serial or offset differs from what the slot's buffer holds.
        std::unique_ptr<erhe::graphics::Buffer> gpu_bounds;
        // The command templates of the GPU command generation
        // (Gpu_cull_classifier::template_bytes_per_entry per entry, at the
        // bounds' entry offsets), written with the bounds.
        std::unique_ptr<erhe::graphics::Buffer> gpu_templates;
        // The entries' PVS columns (Gpu_cull_classifier::
        // column_bytes_per_entry per entry, at the bounds' entry offsets),
        // written with the bounds.
        std::unique_ptr<erhe::graphics::Buffer> gpu_columns;
        // The level of detail settings publish() recorded, whether the
        // frame's lod_header is active, and the level table copied when the
        // working table's serial moved since the slot's copy; its GPU copy
        // (gpu publishes only), written when its serial differs.
        Lod_frame_settings                      lod_settings{};
        bool                                    lod_active{false};
        std::vector<glm::uvec4>                 lod_table;
        uint64_t                                lod_table_serial{0};
        std::unique_ptr<erhe::graphics::Buffer> gpu_lod_table;
        std::size_t                             gpu_lod_table_capacity{0};
        uint64_t                                gpu_lod_table_serial{0};
        std::size_t                             gpu_bounds_capacity{0};
        std::vector<uint64_t>                   gpu_bounds_serials;  // per list: serial written, 0 none
        std::vector<uint32_t>                   gpu_bounds_offsets;  // per list: entry offset written
    };
    [[nodiscard]] auto get_published_slot(uint64_t frame_index) const -> const Draw_list_slot&;

    // Declared BEFORE m_objects: a Draw_list_object holds Material_slot_ids
    // into this set, so the set must outlive the objects that name its slots.
    Material_set                                                     m_material_set;
    Mesh_memory&                                                     m_mesh_memory;
    Shader_variant_cache&                                            m_shader_variant_cache;
    const Primitive_interface&                                       m_primitive_interface;
    std::size_t                                                      m_primitive_record_stride{0};
    std::vector<uint32_t>                                            m_multiview_view_counts;
    std::thread::id                                                  m_owner_thread_id;
    bool                                                             m_exclude_unlit_from_shadows{false};
    Shadow_tint                                                      m_shadow_tint{Shadow_tint::disabled};

    // The working copy (main thread, prepare phase).
    std::vector<Draw_list>                                           m_draw_lists;
    // Last value handed out as a Draw_list::serial / Draw_list::identity.
    uint64_t                                                         m_draw_list_serial  {0};
    uint64_t                                                         m_draw_list_identity{0};
    // Draw_list_content_changes: process-unique id of this scene; the changes since
    // the last publish (the boxes, capacity kept; a change without boxes);
    // m_draw_list_serial at the last publish.
    uint64_t                                                         m_scene_instance{0};
    Draw_list_bounds                                                 m_changed_bounds;
    Draw_list_bounds                                                 m_flag_changed_bounds;
    Draw_list_bounds                                                 m_skinned_changed_bounds;
    bool                                                             m_skinned_pose_missing_logged{false};
    std::vector<uint64_t>                                            m_flag_changed_old_bits;
    std::vector<uint64_t>                                            m_flag_changed_new_bits;
    bool                                                             m_changes_unbounded{false};
    uint64_t                                                         m_published_draw_list_serial{0};
    std::unordered_map<Draw_list_key, uint32_t, Draw_list_key_hash>  m_draw_list_index_by_key;
    std::vector<Draw_list_object>                                    m_objects;
    std::vector<uint32_t>                                            m_free_object_indices;
    std::unordered_map<const erhe::scene::Mesh*, uint32_t>           m_object_index_by_mesh;
    // The non-default Lod records of the meshes (enqueue_set_lod), read by
    // add_entries(). Keyed independently of the objects, because a
    // re-registration releases the object and the record outlives it; erased
    // when the mesh is unregistered or its record returns to the default.
    std::unordered_map<const erhe::scene::Mesh*, erhe::scene::Lod_data> m_lod_by_mesh;
    std::size_t                                                      m_alive_object_count{0};
    // Alive objects with mobility skinned (joint GPU-slot sync scans only these).
    std::vector<uint32_t>                                            m_skinned_object_indices;

    mutable std::mutex                                               m_pending_mutex;
    std::vector<Pending_op>                                          m_pending;
    // flush_pending() swaps m_pending with this and clears it after the
    // ops ran, so both vectors keep their capacity across frames.
    std::vector<Pending_op>                                          m_flushing;
    // Debug label of one draw list, cleared at use (capacity kept).
    std::string                                                      m_list_label;
    // Per-entry pass mask of the draw list being drawn (filter and culling
    // view), resized at use (capacity kept).
    std::vector<std::uint8_t>                                        m_entry_passes;

    // How the draw-list passes get their records, chosen at construction
    // from Primitive_interface::record_indexing: per_pass writes the passing
    // entries' records in every pass (Record_indexing::draw_position);
    // shared uploads each list chunk once per frame (shared_records()) and
    // lets every pass's commands name them.
    enum class Record_upload : uint8_t
    {
        per_pass,
        shared
    };
    // The shared record ranges of one list, one per chunk (a range without
    // buffer is not acquired); kept with its capacity.
    class Shared_list_records
    {
    public:
        std::vector<erhe::graphics::Ring_buffer_range> chunks;
        // The Primitive_buffer the frame's passes over the list bind the
        // ranges of (null: no chunk acquired this frame).
        const Primitive_buffer*                        primitive_buffer{nullptr};
        // The list index is in m_shared_record_lists (some chunk acquired).
        bool                                           in_release_list{false};
    };
    Record_upload                                                    m_record_upload{Record_upload::per_pass};
    // Render phase state, per published list index (capacity kept).
    std::vector<Shared_list_records>                                 m_shared_records;
    // The list indices holding acquired chunks, for release (capacity kept).
    std::vector<std::size_t>                                         m_shared_record_lists;
    // Some range is acquired, for m_shared_record_frame_index (registered
    // with m_cull_frame_registry for release_frame_records()).
    bool                                                             m_shared_records_open{false};
    uint64_t                                                         m_shared_record_frame_index{0};
    std::size_t                                                      m_determinant_flip_count{0};
    std::size_t                                                      m_transform_update_count{0};
    std::size_t                                                      m_refresh_count{0};
    std::size_t                                                      m_slot_sync_count{0};
    std::size_t                                                      m_published_list_copy_count{0};
    // Material reassignments that took the cheap path (D11).
    std::size_t                                                      m_material_slot_update_count{0};

    // Shader-variant identity of each material any registered object uses,
    // with the material's change serial as of the derivation that produced it.
    // NOT the material set's concern: a change here re-registers objects
    // (their draw list identity may have moved), while a change to what a
    // record is written from only dirties the material buffer. Conflating the
    // two would re-register the world on every colour tweak.
    std::unordered_map<const erhe::primitive::Material*, Material_identity> m_material_identity_hashes;

    std::size_t                                                      m_material_change_count{0};

    // Render phase (render thread) state: the resolution cache, one per list
    // index, and the color environment it was resolved against.
    std::vector<Draw_list_resolutions>                               m_resolutions;
    std::vector<const Shader_variant_change*>                        m_variant_changes; // on_variants_changed() scratch, by variant
    Shader_key                                                       m_color_environment_key{};
    bool                                                             m_color_environment_set{false};

    // Render phase (render thread) culling state of the frame being
    // rendered (Q6). The render phase renders one frame at a time, so one
    // set serves every frame in flight: the first add_cull_view() of a new
    // frame index clears it (capacity kept).
    std::vector<Cull_view_tests>                                     m_cull_views;
    // Per view: the entries whose bit its classification set, summed over
    // the classified lists (has_cull_view_survivors()).
    std::vector<std::size_t>                                         m_cull_view_survivors;
    // Classification scratch, one element per entry of the list being
    // classified (capacity kept): the entry has no bounds; the entry is
    // inside the view being classified; the entry is inside the range sphere
    // last tested; the squared distance from that sphere's center to the
    // entry's box; per axis, the distance from that sphere's center to the
    // box's interval on the axis (zero where the interval contains it).
    std::vector<uint32_t>                                            m_cull_unbounded;
    std::vector<uint32_t>                                            m_cull_inside;
    std::vector<uint32_t>                                            m_cull_sphere_inside;
    std::vector<float>                                               m_cull_sphere_distance2;
    std::vector<float>                                               m_cull_sphere_gap_x;
    std::vector<float>                                               m_cull_sphere_gap_y;
    std::vector<float>                                               m_cull_sphere_gap_z;
    // The frame's set was classified (classify_frame_cull_views()): every
    // view has its mask bits written, and no view may be added.
    bool                                                             m_cull_frame_classified{false};
    uint64_t                                                         m_cull_frame_index{0};
    bool                                                             m_cull_frame_started{false};
    // Per published list index: one uint64_t per entry per group of 64
    // views, group-major (mask of entry i, view v at
    // [(v / 64) * entry_count + i], bit v % 64). Cleared when a frame
    // starts and grown with zeros at classification (capacity kept).
    std::vector<std::vector<uint64_t>>                               m_cull_masks;
    // The PVS rule of the frame being rendered (doc/plans/pvs.md "Runtime
    // consumption"): per view its query cells (keep_all for a view without
    // the rule) and counts; per published list the bits the rule removed,
    // in the m_cull_masks layout (written only in a frame with the rule; the
    // classification check compares them with the GPU's culled words); the
    // per-entry culled flags of the list being classified. Capacity kept.
    std::vector<cull_lanes::Pvs_query_cells>                  m_cull_pvs_view_cells;
    std::vector<Pvs_view_counts>                                     m_cull_pvs_view_counts;
    std::vector<std::vector<uint64_t>>                               m_cull_pvs_culled_masks;
    std::vector<uint32_t>                                            m_cull_pvs_culled;
    bool                                                             m_cull_pvs_frame{false};
    // Level of detail selection of the frame being rendered
    // (doc/plans/lod_gpu_selection.md section 3): per view its LOD column
    // (lod_column_none without one), assigned at classification, its
    // shadow mode (section 4) and, for a shadow view, the lod_keys of the
    // color views sampling its map (the union of the callers that share
    // the view; overflow: more distinct ones than color columns, so some
    // has no column); the frame's column count; the distance scratch of
    // lod_lanes() (capacity kept); views past the column limits in the
    // frame, and whether that was logged (once per scene).
    class Lod_sampling_views
    {
    public:
        void add(uint64_t sampling_view_key);

        std::array<uint64_t, max_lod_color_columns> keys    {};
        uint32_t                                    count   {0};
        bool                                        overflow{false};
    };
    // One LOD column of the frame: its view (face 0 of a point light's six
    // faces), purpose and, for a shadow column, the color columns of its
    // sampling views (bit c: color column c) and its level change since the
    // frame before (get_lod_column_change()).
    class Lod_column
    {
    public:
        uint32_t          view             {0};
        Draw_purpose      purpose          {Draw_purpose::color};
        uint32_t          color_column_mask{0};
        uint32_t          changed_entries  {0};
        Lod_column_change change           {Lod_column_change::none};
    };
    std::vector<uint32_t>                                            m_cull_view_lod_columns;
    std::vector<Lod_shadow_mode>                                     m_cull_view_lod_shadow_modes;
    std::vector<Lod_sampling_views>                                  m_cull_view_lod_sampling;
    std::array<Lod_column, max_lod_columns>                          m_lod_columns{};
    uint32_t                                                         m_lod_color_column_count{0};
    // Per color column the frustum flags of the entries of the shadow list
    // being classified (cull_lanes::frustum_inside_lanes()), and its
    // unbounded flags (capacity kept).
    std::array<std::vector<uint32_t>, max_lod_color_columns>         m_lod_color_inside;
    std::vector<uint32_t>                                            m_lod_unbounded;
    // select_list_lod_levels(): the entries of one shadow list a shadow
    // column's pass draws (capacity kept).
    std::vector<uint32_t>                                            m_lod_kept;
    uint32_t                                                         m_lod_column_count{0};
    uint32_t                                                         m_lod_column_overflow_count{0};
    bool                                                             m_lod_column_overflow_logged{false};
    std::vector<float>                                               m_lod_gap;
    std::vector<float>                                               m_lod_distance2;
    // The CPU level region (section 3 "Level regions"), one per frame slot
    // (sized like m_draw_list_slots at the first classification), written
    // by the frame's classification: per published list index one uint32_t
    // per entry per group of 8 columns, group-major (level of entry i in
    // column c at [(c / 8) * entry_count + i], nibble c % 8), for every
    // list of a frame with columns (empty otherwise): a color list's
    // entries in the color columns (0 in the shadow columns), a shadow
    // list's in every column. Capacity kept.
    // The slot also records its frame's selection history inputs
    // (cull_lanes::Lod_history_frame, section 6): the entry layout, the
    // classification setting and the lod_key of each column; the next
    // frame's classification reads the region as its previous levels.
    class Lod_level_slot
    {
    public:
        [[nodiscard]] auto get_history() const -> cull_lanes::Lod_history_frame;

        uint64_t                                frame_index        {0};
        bool                                    classified         {false};
        // The frame's CPU lanes ran (lists hold its levels); false in a
        // Lod_cpu_selection::on_demand frame without a check.
        bool                                    levels_written     {false};
        uint64_t                                entry_layout_serial{0};
        Cull_classification                     classification     {Cull_classification::cpu};
        uint32_t                                column_count       {0};
        std::array<uint64_t, max_lod_columns>   column_keys        {};
        std::vector<std::vector<uint32_t>>      lists;
    };
    std::vector<Lod_level_slot>                                      m_lod_level_slots;
    // Per LOD column of the frame being rendered, the previous frame's
    // column with the same lod_key whose levels the hysteresis reads
    // (cull_lanes::match_lod_previous_columns(); lod_column_none: the
    // column's selection starts fresh), shared by both classification
    // paths (the GPU view record's previous column).
    std::array<uint32_t, max_lod_columns>                            m_lod_previous_columns{};
    // Hysteresis diagnostics (render phase; Lod_level_capture).
    std::size_t                                                      m_lod_history_restart_count{0};
    std::size_t                                                      m_lod_history_shift_count  {0};
    [[nodiscard]] auto get_lod_level_slot(uint64_t frame_index) const -> const Lod_level_slot&;
    // The column assignment of the frame's views (classify_cull_views()).
    void assign_lod_columns(const Draw_list_slot& slot, Lod_level_slot& level_slot);
    // The masks of one published list against every view of its purpose
    // (classify_cull_views(); masks and pvs_culled_masks, null without the
    // PVS rule, are the list's, from zero).
    void classify_list_cull_masks(
        const Draw_list&        draw_list,
        std::vector<uint64_t>&  masks,
        std::vector<uint64_t>*  pvs_culled_masks
    );
    // The levels of one published list in every column of the frame
    // (classify_cull_views(), after the list's masks; level_words zeroed,
    // the list's words of the frame's level slot): the selection of each
    // color column and, for a shadow list, of each shadow column for the
    // entries its view keeps, with the sampling views' levels, and the
    // shadow column's changed_entries (doc/plans/lod_gpu_selection.md
    // section 4); previous_level_slot (null: none) holds the matched
    // previous columns' levels (hysteresis).
    void select_list_lod_levels(
        const Draw_list_slot&  slot,
        std::size_t            list_index,
        const Lod_level_slot*  previous_level_slot,
        float                  lod_threshold2,
        float                  lod_coarsen_threshold2,
        std::vector<uint32_t>& level_words
    );
    // request_lod_level_capture(): the requested object and stage under the
    // mutex; the capture is filled by the classification of the next frame.
    void capture_lod_levels(const Draw_list_slot& slot, const Lod_level_slot& level_slot);
    std::mutex                                                       m_lod_capture_mutex;
    bool                                                             m_lod_capture_requested{false};
    bool                                                             m_lod_capture_complete {false};
    // levels_from_gpu: the capture of frame m_lod_capture_frame_index waits
    // for that frame's GPU levels (decode_completed_lod_levels()).
    bool                                                             m_lod_capture_awaits_gpu{false};
    uint64_t                                                         m_lod_capture_frame_index{0};

    // Lod_cpu_selection::on_demand (doc/plans/lod_gpu_selection.md section
    // 9, decisions 5 and 6; doc/erhe/draw_list_renderer.md R1c "CPU level
    // source"), render phase. Per frame slot: a persistent host-readable
    // copy of the frame's GPU level region with the shadow columns' change
    // counts in front (lod_change_words words, then group_count *
    // entry_count level words), written by the frame's classification
    // dispatch and decoded by the first classification after the device
    // reports the frame completed (Device::is_frame_completed()) or, when
    // the device reports it later, by the frame that reuses the slot
    // (which waited for its retirement), whichever comes first, so the CPU
    // consumers read the newest completed frame. Grown to the slot's high-water size only while nothing is
    // pending in it.
    static constexpr std::size_t lod_change_words{max_lod_columns};
    class Lod_level_readback
    {
    public:
        std::unique_ptr<erhe::graphics::Buffer>   buffer;
        std::size_t                               byte_count         {0};
        uint64_t                                  frame_index        {0};
        uint32_t                                  entry_count        {0};
        uint32_t                                  group_count        {0};
        uint32_t                                  column_count       {0};
        uint64_t                                  entry_layout_serial{0};
        std::array<uint64_t, max_lod_columns>     column_keys        {};
        std::array<uint32_t, max_lod_columns>     previous_columns   {};
        std::array<Draw_purpose, max_lod_columns> column_purposes    {};
        bool                                      pending            {false};
    };
    std::vector<Lod_level_readback>                                  m_lod_level_readbacks;
    // The newest decoded frame's GPU levels (the region's layout over all
    // published lists back to back; capacity kept) and its column keys.
    class Lod_retired_levels
    {
    public:
        bool                                    valid              {false};
        uint64_t                                frame_index        {0};
        uint32_t                                entry_count        {0};
        uint32_t                                group_count        {0};
        uint32_t                                column_count       {0};
        uint64_t                                entry_layout_serial{0};
        std::array<uint64_t, max_lod_columns>   column_keys        {};
        std::vector<uint32_t>                   words;
    };
    Lod_retired_levels                                               m_lod_retired_levels;
    // The shadow columns' level changes of the frames the frame being
    // rendered decoded (oldest first; capacity kept): per frame its column
    // keys and whether each column changed (no previous column, or some
    // kept entry's level changed). m_lod_retired_gap: some decoded frame
    // did not follow the one decoded before it (a frame without a
    // readback), so every column counts as changed.
    class Lod_retired_change_frame
    {
    public:
        uint64_t                                       frame_index    {0};
        uint32_t                                       column_count   {0};
        std::array<uint64_t, max_lod_columns>          column_keys    {};
        std::array<uint32_t, max_lod_columns>          changed_entries{};
        std::array<Lod_column_change, max_lod_columns> change         {};
    };
    std::vector<Lod_retired_change_frame>                            m_lod_retired_change_frames;
    std::size_t                                                      m_lod_retired_change_frame_count{0};
    bool                                                             m_lod_retired_gap{false};
    bool                                                             m_lod_has_decoded_frame{false};
    uint64_t                                                         m_lod_last_decoded_frame{0};
    // The frame being rendered reads its CPU levels from the retired GPU
    // levels (an on_demand frame without CPU lanes).
    bool                                                             m_lod_levels_retired{false};
    bool                                                             m_lod_cpu_selection_refusal_logged{false};
    bool                                                             m_lod_cpu_selection_on_demand_logged{false};
    // The frame being rendered is an on_demand frame with an active
    // selection (its dispatch counts the shadow columns' changes and copies
    // the region for the host).
    bool                                                             m_lod_frame_on_demand{false};
    // The lag of the retired levels (classified frame minus the newest
    // decoded frame), summarized in the log every lod_lag_log_frames
    // on_demand frames.
    static constexpr uint64_t lod_lag_log_frames{600};
    uint64_t                                                         m_lod_lag_frames{0};
    uint64_t                                                         m_lod_lag_sum   {0};
    uint64_t                                                         m_lod_lag_min   {0};
    uint64_t                                                         m_lod_lag_max   {0};
    uint64_t                                                         m_lod_lag_none  {0};
    // classify_frame_cull_views(): decodes every pending level readback of
    // a completed frame, oldest first.
    void decode_completed_lod_levels(uint64_t frame_index);
    // classify_cull_views() of a GPU-classified frame: a requested
    // classification check records this frame (the first one classified on
    // the GPU after the request); true when the frame is the check's.
    [[nodiscard]] auto begin_gpu_cull_check_frame(uint64_t frame_index) -> bool;
    // dispatch_gpu_cull_views(): copies the frame's level region and change
    // counts into its readback slot (on_demand frames).
    void record_lod_level_readback(uint64_t frame_index, erhe::graphics::Command_buffer& command_buffer);
    // The newest decoded frame's column for lod_key (lod_column_none:
    // none, or the decoded frame has another entry layout).
    [[nodiscard]] auto find_retired_lod_column(const Draw_list_slot& slot, uint64_t lod_key) const -> uint32_t;
    std::vector<Draw_list_object_id>                                 m_lod_capture_objects;
    std::optional<uint64_t>                                          m_lod_capture_target_frame;
    Lod_level_capture                                                m_lod_capture{};
    void count_lazy_resolution();
    mutable std::mutex                                               m_resolution_counters_mutex; // the two counts below: the render phase writes, the main thread reads
    std::size_t                                                      m_color_environment_change_count{0};
    std::size_t                                                      m_lazy_resolution_count{0};

    // One per caster filter prepared (added by prepare_shadow_bounds(); a
    // track never moves). The count is read by the render phase of an
    // earlier frame while the prepare phase adds a track: under the mutex.
    static constexpr std::size_t                                     max_shadow_bounds_tracks{4};
    std::array<Shadow_bounds_track, max_shadow_bounds_tracks>        m_shadow_bounds_tracks;
    std::size_t                                                      m_shadow_bounds_track_count{0};
    mutable std::mutex                                               m_shadow_bounds_track_mutex;
    // One per frame in flight (sized by the first publish()).
    std::vector<Draw_list_slot>                                      m_draw_list_slots;
    uint64_t                                                         m_shadow_bounds_serial{1};
    // The last Shadow_bounds::extents_identity serial handed out (every track's are distinct).
    uint64_t                                                         m_extents_serial{0};
    std::size_t                                                      m_shadow_bounds_gather_count{0};

    // GPU classification (doc/plans/culling.md phase 5), main thread. The
    // GPU bounds live in the frame slots (Draw_list_slot::gpu_bounds); the
    // timers are created at the first gpu publish.
    Gpu_cull_classifier*                                             m_gpu_cull_classifier{nullptr};
    Cull_frame_registry&                                             m_cull_frame_registry;
    Cull_classification                                              m_published_cull_classification{Cull_classification::cpu};
    Occlusion_culling                                                m_published_occlusion_culling{Occlusion_culling::off};
    Pvs_culling                                                      m_published_pvs_culling{Pvs_culling::off};
    Lod_frame_settings                                               m_published_lod_settings{};
    bool                                                             m_published_lod_active{false};
    // Level of detail (doc/plans/lod_gpu_selection.md section 3), prepare
    // phase: the level table rows (get_lod_table()), its serial, the row
    // blocks by first row and by content, the released blocks, and the
    // registered entries with a chain.
    class Lod_table_block
    {
    public:
        uint32_t    row_count{0};
        std::size_t references{0};
    };
    std::vector<glm::uvec4>                                          m_lod_table_rows;
    uint64_t                                                         m_lod_table_serial{0};
    std::unordered_map<uint32_t, Lod_table_block>                    m_lod_table_blocks;
    std::unordered_map<uint64_t, std::vector<uint32_t>>              m_lod_table_blocks_by_hash;
    std::vector<uint32_t>                                            m_lod_table_free_blocks;
    std::size_t                                                      m_lod_chain_entry_count{0};
    std::size_t                                                      m_gpu_lod_table_write_count{0};
    // Potentially visible sets (doc/plans/pvs.md), prepare phase: the
    // database set_pvs_database() set, per column the number of live entries
    // naming it, the columns whose count dropped to 0 in the current flush,
    // the staleness callback and whether it was called for this database.
    std::shared_ptr<const erhe::scene::Pvs_database>                 m_pvs_database;
    std::function<std::string_view(const erhe::scene::Mesh&)>       m_pvs_identity_function;
    std::vector<uint32_t>                                            m_pvs_column_entry_counts;
    std::vector<uint32_t>                                            m_pvs_dropped_columns;
    std::function<void()>                                            m_pvs_stale_callback;
    bool                                                             m_pvs_stale_reported{false};
    // PVS page streaming (doc/plans/pvs.md "Residency and streaming"),
    // prepare phase: the settings, the residency of the database (made by
    // set_pvs_database() and set_pvs_streaming_settings(), with a new
    // generation each time), the worker that reads pages, the page in
    // flight, the read being placed, and the statistics.
    Pvs_streaming_settings                                           m_pvs_streaming_settings{};
    std::unique_ptr<Pvs_residency>                                   m_pvs_residency;
    uint64_t                                                         m_pvs_residency_generation{0};
    Pvs_page_read_executor                                           m_pvs_read_executor;
    // A draw's own batch (create_draw_pipelines(); render thread).
    Render_pipeline_batch                                            m_draw_pipeline_batch;
    std::function<void()>                                            m_content_pipelines_callback; // render thread
    // The gate of request_*_pipelines() (render thread): any change of the
    // resolutions moves m_resolution_serial; the frame of the last request,
    // whether that frame walks every selection, the selection hashes of that
    // frame and the frame before, and what the last walk saw.
    uint64_t                                                         m_resolution_serial            {0};
    uint64_t                                                         m_pipeline_request_frame       {~uint64_t{0}};
    bool                                                             m_pipeline_request_all         {false};
    std::vector<uint64_t>                                            m_pipeline_request_hashes;
    std::vector<uint64_t>                                            m_previous_pipeline_request_hashes;
    uint64_t                                                         m_pipeline_walk_resolution_serial{~uint64_t{0}};
    uint64_t                                                         m_pipeline_walk_list_serial    {~uint64_t{0}};
    // The gate of a collect pass, which leaves the state above to the walk after it.
    uint64_t                                                         m_collect_request_frame        {~uint64_t{0}};
    std::size_t                                                      m_collect_request_index        {0};
    bool                                                             m_collect_request_all          {false};
    std::size_t                                                      m_pipeline_request_walk_count  {0};
    std::unique_ptr<Pvs_page_streamer>                               m_pvs_page_streamer;
    uint32_t                                                         m_pvs_read_page{Pvs_residency::no_page};
    Pvs_page_read                                                    m_pvs_read{};
    // The read's placement, waiting for the frame that may write its slot.
    Pvs_placement                                                    m_pvs_placement{};
    bool                                                             m_pvs_placement_pending{false};
    uint64_t                                                         m_pvs_uploads{0};
    uint64_t                                                         m_pvs_evictions{0};
    uint64_t                                                         m_pvs_last_frame_index{0};
    uint32_t                                                         m_pvs_last_frame_uploads{0};
    uint32_t                                                         m_pvs_last_frame_evictions{0};
    uint32_t                                                         m_pvs_max_uploads_per_frame{0};
    uint32_t                                                         m_pvs_max_resident_pages{0};
    // Prepare phase -> render phase: the placed pages' words.
    Pvs_page_upload_queue                                            m_pvs_upload_queue;
    // Render phase: the resident slots of the frame's residency generation
    // (made when the frame's slot names another generation), and the small
    // buffers bound for the slots, the page table and the culled words in a
    // frame without the rule. The render phase's streaming counters are
    // read by the main thread (get_pvs_streaming_status()) under the mutex.
    std::unique_ptr<Pvs_gpu_database>                                m_pvs_gpu_database;
    std::unique_ptr<erhe::graphics::Buffer>                          m_pvs_unused_database_buffer;
    std::unique_ptr<erhe::graphics::Buffer>                          m_pvs_unused_culled_buffer;
    std::unique_ptr<erhe::graphics::Buffer>                          m_pvs_unused_pages_buffer;
    mutable std::mutex                                               m_pvs_render_counters_mutex;
    uint64_t                                                         m_pvs_render_generation{0};
    uint64_t                                                         m_pvs_applied_uploads{0};
    uint64_t                                                         m_pvs_nonresident_views{0};
    uint64_t                                                         m_pvs_nonresident_culled{0};
    bool                                                             m_pvs_nonresident_logged{false};
    // Bumped whenever an entry is added to, removed from or moved within a
    // list (registration, unregistration, swap-remove, rebuild_all()).
    uint64_t                                                         m_entry_layout_serial{1};
    // Moves at every change of an object's flag bits (set_object_flags()).
    uint64_t                                                         m_flag_serial{0};
    bool                                                             m_gpu_cull_refusal_logged{false};
    bool                                                             m_occlusion_refusal_logged{false};
    std::size_t                                                      m_gpu_bounds_write_count{0};
    std::unique_ptr<erhe::graphics::Gpu_timer>                       m_gpu_cull_timer;
    // The check request and its read back state, shared with the
    // completion handlers that copy the mask readbacks.
    std::shared_ptr<Gpu_cull_check>                                  m_gpu_cull_check;

    // GPU command generation (doc/plans/culling.md phase 6), render phase
    // state of the frame being rendered, started over by the frame's first
    // add_cull_view() (begin_cull_frame()). One job per (shadow view, shadow
    // list chunk) and per (color selection, color list chunk): its view and
    // filter (view in bits 0..15, index into the frame's filter table in
    // bits 16..31), first entry (all published lists back to back), entry
    // count and the offset of its dense commands, in commands; the uvec4 of
    // cull_compact.comp's job table.
    class Gpu_cull_job
    {
    public:
        uint32_t view_and_filter{0};
        uint32_t entry_begin    {0};
        uint32_t entry_count    {0};
        uint32_t command_offset {0};
    };
    static_assert(sizeof(Gpu_cull_job) == (4 * sizeof(uint32_t)));
    // What the CPU knows of each job beside the GPU table: the culling view,
    // the filter's index, the published list, the chunk's first entry in it
    // and the color selection (Command_selection_id::none for a shadow job)
    // and the view's LOD column (lod_column_none: the job draws the template
    // ranges).
    class Gpu_job_info
    {
    public:
        uint32_t             view       {0};
        uint32_t             filter     {0};
        uint32_t             list_index {0};
        uint32_t             chunk_begin{0};
        Command_selection_id selection  {Command_selection_id::none};
        uint32_t             lod_column {lod_column_none};
    };
    static constexpr uint32_t                                        c_no_gpu_job{UINT32_MAX};
    // The frame's selection (set_shadow_command_selection()); the layers
    // are a copy (capacity kept).
    bool                                                             m_shadow_selection_set{false};
    uint64_t                                                         m_shadow_selection_frame_index{0};
    std::vector<erhe::scene::Layer_id>                               m_shadow_selection_layers;
    const Primitive_buffer*                                          m_shadow_selection_primitive_buffer{nullptr};
    // The frame's color selections (add_color_command_selection()), their
    // layers back to back in m_color_selection_layers, and per selection its
    // consecutive jobs (filled by generate_gpu_commands()); capacity kept.
    class Color_selection_record
    {
    public:
        Cull_view               cull_view       {Cull_view::none};
        erhe::Item_filter       filter          {};
        uint32_t                layer_begin     {0};
        uint32_t                layer_count     {0};
        Draw_blending_selection blending        {Draw_blending_selection::opaque_only};
        const Primitive_buffer* primitive_buffer{nullptr};
        Gpu_command_key         key             {};
    };
    std::vector<Color_selection_record>                              m_color_selections;
    std::vector<erhe::scene::Layer_id>                               m_color_selection_layers;
    // The frame's jobs, their CPU side and filter table, and the lookups of
    // a list's first job (its chunks' jobs are consecutive) or c_no_gpu_job:
    // shadow at [view * m_gpu_job_list_count + list], color at
    // [selection * m_gpu_job_list_count + list] (capacity kept).
    std::vector<Gpu_cull_job>                                        m_gpu_jobs;
    std::vector<Gpu_job_info>                                        m_gpu_job_infos;
    std::vector<erhe::Item_filter>                                   m_gpu_job_filters;
    std::vector<uint32_t>                                            m_gpu_shadow_job_lookup;
    std::vector<uint32_t>                                            m_gpu_color_job_lookup;
    std::size_t                                                      m_gpu_job_list_count{0};
    // The frame's generated commands and counts (null: none this frame):
    // device ring buffer regions released at the dispatch, kept by the ring
    // until the frame retired.
    const erhe::graphics::Buffer*                                    m_gpu_command_buffer{nullptr};
    std::size_t                                                      m_gpu_command_byte_offset{0};
    const erhe::graphics::Buffer*                                    m_gpu_count_buffer{nullptr};
    std::size_t                                                      m_gpu_count_byte_offset{0};
    std::unique_ptr<erhe::graphics::Gpu_timer>                       m_gpu_command_timer;
    // Each shadow pass draws its view's jobs as prepared count draws
    // (erhe::graphics Indirect_count_draws, one per Draw_list_scene, created
    // at the first prepare; prepare_gpu_shadow_pass()). The frame's jobs as
    // prepare jobs (absolute command offsets) and its index buffer table,
    // built with the job table; per view its consecutive jobs; the current
    // pass's view, jobs, rebased prepare jobs and set (job j of the frame is
    // job j - first_job of the set). Persistent scratch, capacity kept.
    class Gpu_job_range
    {
    public:
        uint32_t first_job{0};
        uint32_t job_count{0};
    };
    std::unique_ptr<erhe::graphics::Indirect_count_draws>            m_gpu_indirect_count_draws;
    std::vector<erhe::graphics::Indirect_count_draw_job>             m_gpu_indirect_count_jobs;
    std::vector<erhe::graphics::Indirect_count_index_buffer>         m_gpu_indirect_count_index_buffers;
    std::vector<Gpu_job_range>                                m_gpu_shadow_view_jobs;
    Cull_view                                                        m_gpu_pass_cull_view{Cull_view::none};
    Gpu_job_range                                             m_gpu_pass_jobs{};
    std::vector<erhe::graphics::Indirect_count_draw_job>             m_gpu_pass_indirect_count_jobs;
    erhe::graphics::Indirect_count_draw_set                          m_gpu_indirect_count_draw_set{};
    // The color jobs (one consecutive run after the shadow jobs) prepared
    // once per frame as one set of their own Indirect_count_draws (created
    // at the first color prepare), drawn by every color pass of the frame
    // (several of them inside one render pass, so not one prepare per pass).
    std::unique_ptr<erhe::graphics::Indirect_count_draws>            m_gpu_color_indirect_count_draws;
    std::vector<erhe::graphics::Indirect_count_draw_job>             m_gpu_color_indirect_count_jobs;
    erhe::graphics::Indirect_count_draw_set                          m_gpu_color_indirect_count_draw_set{};
    Gpu_job_range                                             m_gpu_color_jobs{};
    // Per frame slot: the count readback of the slot's last frame with
    // GPU-generated shadow commands, until decode_retired_gpu_counts()
    // of the frame reusing the slot, and the decoded counts. Each slot owns a
    // persistent host-readable buffer outside the ring buffers: a ring range
    // held across frames is reclaimed as soon as its acquire frame completes.
    // The buffer grows to the slot's high-water count bytes (capacity kept);
    // a slot is regrown only when no readback is pending in it.
    class Gpu_count_readback
    {
    public:
        std::unique_ptr<erhe::graphics::Buffer> buffer;
        std::size_t                             byte_count {0};
        uint64_t                                frame_index{0};
        std::size_t                             view_count {0};
        std::vector<uint32_t>                   job_views;
        // Per job its color selection (none: a shadow job), and the frame's
        // selection keys.
        std::vector<Command_selection_id>       job_selections;
        std::vector<Gpu_command_key>            selection_keys;
        bool                                    pending    {false};
    };
    std::vector<Gpu_count_readback>                                  m_gpu_count_readbacks;
    std::vector<Gpu_shadow_view_counts>                              m_retired_gpu_shadow_view_counts;
    // The decoded frame's counts per color selection (capacity kept).
    class Retired_color_selection_counts
    {
    public:
        Lod_level_counts lod_counts{};
        Gpu_command_key key     {};
        uint32_t        drawn   {0};
        uint32_t        filtered{0};
    };
    std::vector<Retired_color_selection_counts>                      m_retired_gpu_color_counts;
    Retired_gpu_shadow_counts                                        m_retired_gpu_shadow_counts{};
    bool                                                             m_has_retired_gpu_shadow_counts{false};

    // Raster occlusion test (doc/plans/occlusion_culling.md), render phase.
    // The frame's occlusion views (add_occlusion_view(), cleared by
    // begin_cull_frame(); capacity kept).
    class Occlusion_view_record
    {
    public:
        Cull_view       cull_view {Cull_view::none};
        glm::vec4       near_plane{0.0f};
        Gpu_command_key key       {};
        // In an Occlusion_slot's views: the frame's occlusion pass of the
        // view drew (draw_occlusion()). Only drawn views' words are consumed
        // by the next frame: an undrawn view's tested entries have no bits
        // and would all read as occluded.
        bool            drawn     {false};
    };
    std::vector<Occlusion_view_record>                               m_occlusion_views;
    // Per frame slot: the occlusion words of the slot's last frame with
    // occlusion views, in one persistent host-readable buffer outside the
    // ring buffers (written by that frame's classification and occlusion
    // passes, read by the CPU once the frame retired): the test region at
    // 0 and the result region at result_offset, group_count * entry_count
    // uvec2 each (cull_classify.comp). Grows to the slot's high-water size
    // (logged), only while nothing is pending in it.
    class Occlusion_slot
    {
    public:
        // Device memory: only the GPU reads and writes the words.
        std::unique_ptr<erhe::graphics::Buffer> buffer;
        // Host memory copy of the words for an occlusion check: written by
        // record_frame_end() of the frame the check records, read once the
        // frame retired (decode_retired_occlusion()). Created by the first
        // check, regrown with the words.
        std::unique_ptr<erhe::graphics::Buffer> readback;
        std::size_t                             readback_bytes{0};
        std::size_t                             region_bytes {0};
        std::size_t                             bind_bytes   {0}; // region_bytes, at least the smallest binding
        std::size_t                             result_offset{0};
        std::size_t                             culled_offset{0};
        // The occlusion pass's index buffer (occlusion_test.vert): the
        // 18-index pattern of entry e at 7 e, uint32, for index_capacity
        // entries; grown with the slot (the slot's previous frame retired).
        std::unique_ptr<erhe::graphics::Buffer> index_buffer;
        std::size_t                             index_capacity{0};
        uint64_t                                entry_layout_serial{0};
        // The frame consumed the previous frame's words (its culled region
        // is meaningful).
        bool                                    consumed_previous{false};
        uint64_t                                frame_index  {0};
        uint32_t                                entry_count  {0};
        uint32_t                                group_count  {0};
        // The frame wrote occlusion words that were not decoded yet.
        bool                                    pending      {false};
        // Some frame's classification read buffer as its previous words
        // since the slot's last frame (previous_reader_frame: that frame,
        // verified earlier than the rewriting frame). That reader is the
        // frame after the slot's last frame, which may still be in flight
        // when the slot's next frame rewrites the words: the rewrite waits
        // for the read (an earlier-submissions barrier).
        bool                                    previous_reader      {false};
        uint64_t                                previous_reader_frame{0};
        std::vector<Occlusion_view_record>      views;
    };
    std::vector<Occlusion_slot>                                      m_occlusion_slots;
    // The GPU level region (doc/plans/lod_gpu_selection.md section 3
    // "Level regions"), one per frame slot (sized like m_draw_list_slots):
    // written by the slot's frame's classification (cull_classify.comp,
    // group_count * entry_count uint32 words, the CPU level words' layout
    // over all published lists back to back), read by its compaction
    // (cull_compact.comp). Device memory outside the ring buffers, so the
    // next frame's classification can read it (hysteresis, its previous
    // region); grown to the slot's high-water size (logged). The slot's own
    // previous frame retired before its prepare phase, but the frame after
    // it may still be reading the region as its previous one: the rewrite
    // waits for that read (an earlier-submissions barrier whenever
    // previous_reader is set), and a grown slot's old Buffer frees its GPU
    // memory only once the frames recorded before its destruction completed
    // (erhe::graphics Buffer destruction is deferred).
    class Lod_region_slot
    {
    public:
        std::unique_ptr<erhe::graphics::Buffer> buffer;
        std::size_t                             region_bytes       {0};
        std::size_t                             bind_bytes         {0}; // region_bytes, at least the smallest binding
        uint64_t                                frame_index        {0};
        uint32_t                                entry_count        {0};
        uint32_t                                group_count        {0};
        uint64_t                                entry_layout_serial{0};
        // Some frame's classification read buffer as its previous level
        // region since the slot's last write (previous_reader_frame: that
        // frame, verified earlier than the rewriting frame).
        bool                                    previous_reader    {false};
        uint64_t                                previous_reader_frame{0};
    };
    std::vector<Lod_region_slot>                                     m_lod_region_slots;
    // Bound as the previous level region of a dispatch without history
    // (the shader reads it only for a view with a previous column).
    std::unique_ptr<erhe::graphics::Buffer>                          m_lod_no_previous_buffer;
    // dispatch_gpu_cull_views(): the frame slot's region sized for the
    // frame and stamped with it.
    void prepare_lod_region_slot(uint64_t frame_index, std::size_t entry_count, std::size_t group_count, uint64_t entry_layout_serial);
    [[nodiscard]] auto get_lod_region_slot(uint64_t frame_index) const -> const Lod_region_slot&;
    // The frame being rendered dispatched its occlusion words (draw_occlusion()
    // may draw, record_frame_end() orders them for the host).
    uint64_t                                                         m_occlusion_frame_index{0};
    bool                                                             m_occlusion_frame_active{false};
    // Some frame dispatched occlusion words (m_occlusion_frame_index names
    // the newest), and the buffer bound for the previous words when none
    // are consumed.
    bool                                                             m_has_occlusion_frame{false};
    std::unique_ptr<erhe::graphics::Buffer>                          m_occlusion_no_previous_buffer;
    // The decoded frame's counts per occlusion view key (capacity kept).
    class Retired_occlusion_view_counts
    {
    public:
        Gpu_command_key key     {};
        uint32_t        tested  {0};
        uint32_t        occluded{0};
        uint32_t        untested{0};
        uint32_t        culled  {0};
    };
    std::vector<Retired_occlusion_view_counts>                       m_retired_occlusion_counts;
    uint64_t                                                         m_retired_occlusion_frame_index{0};
    bool                                                             m_has_retired_occlusion_counts{false};
    // The occlusion check (diagnostic; shared with nothing but guarded by
    // its mutex: requested and polled on the main thread, captured and
    // decoded on the render thread).
    std::shared_ptr<Gpu_occlusion_check>                             m_occlusion_check;
};

} // namespace erhe::scene_renderer
