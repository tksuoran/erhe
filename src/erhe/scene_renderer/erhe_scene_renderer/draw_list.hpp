#pragma once

#include "erhe_scene_renderer/shadow_caster_class.hpp"
#include "erhe_scene_renderer/draw_list_entry.hpp"
#include "erhe_scene_renderer/draw_list_key.hpp"
#include "erhe_scene_renderer/shader_variant_resolution.hpp"

#include "erhe_item/item_flags.hpp"
#include "erhe_math/aabb.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace erhe::graphics {
    class Base_render_pipeline;
    class Shader_stages;
}

namespace erhe::scene_renderer {

// The objects that cast shadows; a caller may narrow it
// (Shadow_renderer::Render_parameters::caster_filter).
inline constexpr erhe::Item_filter shadow_caster_filter{
    .require_all_bits_set           = erhe::Item_flags::visible | erhe::Item_flags::active | erhe::Item_flags::shadow_cast,
    .require_at_least_one_bit_set   = 0u,
    // proxy_hidden: visually replaced by a render_proxy that casts the
    // shadows instead (lightmap piece meshes).
    .require_all_bits_clear         = erhe::Item_flags::proxy_hidden,
    .require_at_least_one_bit_clear = 0u
};

// Shadow caster sub-variant (doc/erhe/draw_list_renderer.md R4a):
// which forced VARIANT bits the shadow pass draws with. Selected by the
// caller per shadow pass, exactly as Shadow_renderer chooses today.
enum class Shadow_sub_variant : uint8_t
{
    depth_only          = 0, // directional / spot, depth technique
    depth_only_distance = 1, // directional / spot, distance technique (VARIANT_SHADOW_DISTANCE)
    cube                = 2, // point light cube faces (VARIANT_SHADOW_CUBE)
    // The tint casters of the three passes above (VARIANT_SHADOW_TINT,
    // doc/erhe/shadows.md "Transparent shadows"): these draw the lists of
    // Shadow_caster_class::tint, the three above the occluder lists.
    tint_depth          = 3,
    tint_distance       = 4,
    tint_cube           = 5,
    count               = 6
};

[[nodiscard]] auto get_shadow_caster_class(Shadow_sub_variant sub_variant) -> Shadow_caster_class;

// Whether a shadow draw's projection reverses the winding its pipeline was
// built for (a cube face pass's clip-space y flip): the draw then takes the
// winding-flipped pipeline variants.
enum class Shadow_pass_winding : uint8_t
{
    as_pipeline = 0,
    reversed    = 1
};

[[nodiscard]] auto c_str(Shadow_sub_variant sub_variant) -> const char*;

// Color draw sub-variant (doc/erhe/draw_list_renderer.md "Depth-only color
// sub-variant"): what the color lists draw with. standard: the lit variant
// (with the view's shader debug mode and overdraw counting). depth_only:
// VARIANT_DEPTH_ONLY, for passes that write only depth and stencil (the
// editor's selection stencil masks); an alpha-tested list keeps its
// material's discard (ERHE_VARIANT_DEPTH_ONLY_ALPHA_TEST in
// erhe_standard_variant.glsl), every other list is a position pass. Selected
// by the caller per color pass, resolved per list like the view axes.
enum class Color_sub_variant : uint8_t
{
    standard   = 0,
    depth_only = 1
};

[[nodiscard]] auto c_str(Color_sub_variant sub_variant) -> const char*;

// The potentially visible set bake's raster pass (doc/plans/pvs.md "Bake"
// 4; Draw_list_scene::draw_pvs_face()): which forced VARIANT bit the color
// lists draw with into the layered buffer.
enum class Pvs_sub_variant : uint8_t
{
    depth = 0, // VARIANT_PVS_DEPTH: the closest depth per (pixel, layer)
    id    = 1, // VARIANT_PVS_ID: the entries at that depth
    count = 2
};

[[nodiscard]] auto c_str(Pvs_sub_variant sub_variant) -> const char*;

// Which erhe::primitive::Blending_class lists a color draw takes (R7).
enum class Draw_blending_selection : uint8_t
{
    opaque_only       = 0,
    alpha_tested_only = 1,
    translucent_only  = 2,
    all               = 3  // every class, in erhe::primitive::blending_class_draw_order
};

[[nodiscard]] auto is_blending_class_selected(Draw_blending_selection selection, erhe::primitive::Blending_class blending_class) -> bool;

// One culling view of the frame being rendered
// (doc/erhe/draw_list_renderer.md Q6): the index
// Draw_list_scene::add_cull_view() handed out for the view's planes, or
// none: the pass draws every entry passing its filter (multiview passes,
// passes without planes).
enum class Cull_view : uint16_t
{
    none = 0xffffu
};

// One color pass's selection in a frame's GPU command generation
// (Draw_list_scene::add_color_command_selection(), doc/plans/culling.md
// "Open", the color passes item): an index into the frame's selections, or
// none (the pass writes its commands on the CPU).
enum class Command_selection_id : uint32_t
{
    none = 0xffffffffu
};

// The caller's identity of a color pass over one view, stable across
// frames (the editor: the composition pass and the scene view). The GPU
// counts of a selection arrive frames in flight late
// (Draw_list_scene::get_retired_gpu_color_counts()); this names the
// selection those counts belong to.
class Gpu_command_key
{
public:
    const void* pass{nullptr};
    const void* view{nullptr};

    [[nodiscard]] auto operator==(const Gpu_command_key& other) const -> bool = default;
};

// The range sphere of a point light (Draw_list_scene::add_point_light_cull_views()):
// the light's position and range, the first test of its six cube face views,
// so an entry whose box lies wholly outside the sphere is outside every face.
class Cull_sphere
{
public:
    glm::vec3 center{0.0f};
    float     radius{0.0f};
};

enum class Cull_view_kind : uint8_t
{
    planes,    // the planes alone
    cube_face  // the range sphere first, then the face's octant
};

// How a view's level of detail selection measures distance
// (doc/plans/lod_gpu_selection.md section 2): perspective from the view
// origin to the closest point of the entry's box; orthographic with
// distance 1.
enum class Lod_projection : uint8_t
{
    perspective  = 0,
    orthographic = 1
};

[[nodiscard]] auto c_str(Lod_projection projection) -> const char*;

// The level of detail column of a culling view
// (doc/plans/lod_gpu_selection.md section 3 "Columns"): one per color view
// with a Lod_view, one per 2D shadow view with a Lod_view and one per
// shadowed point light (its six face views share it) in a frame whose
// selection is active, at most max_lod_columns per frame, of which at most
// max_lod_color_columns color columns. The color columns come first
// (columns 0 .. color count - 1), so they share the first word of the
// level words.
constexpr uint32_t lod_column_none      {0xffffffffu};
constexpr uint32_t max_lod_columns      {64};
constexpr uint32_t max_lod_color_columns{8};

// The light kinds of a shadow view's lod_key (make_shadow_lod_key()).
enum class Lod_shadow_kind : uint8_t
{
    spot        = 1,
    point       = 2,
    directional = 3
};

// The lod_key of a shadow view (doc/plans/lod_gpu_selection.md section 6),
// node-free: the light's id and kind, and view_key: for a directional pass,
// which is fitted to a camera, the lod_key of the color view it is fitted
// to; for a spot or point pass, its casters (make_shadow_caster_key()), since
// a light has one pass per caster filter. The kind sits in the top two bits,
// so a shadow key never equals a color view's key (a scene view serial id)
// nor 0. Verifies light_id < 2^32 and view_key < 2^30.
[[nodiscard]] auto make_shadow_lod_key(Lod_shadow_kind kind, std::size_t light_id, uint64_t view_key) -> uint64_t;
// The view_key of a spot or point pass drawing the casters of filter: 0 for
// shadow_caster_filter, else a nonzero 30-bit hash of the filter.
[[nodiscard]] auto make_shadow_caster_key(const erhe::Item_filter& filter) -> uint64_t;

// The level of detail selection inputs of one culling view
// (Draw_list_scene::add_cull_view(), doc/plans/lod_gpu_selection.md section
// 3 "Per view and per frame"): the selection origin (a camera position, or
// a light position, in world space), the projection scale in pixels per
// unit of tangent (viewport height / (tan(up) - tan(down)); orthographic:
// viewport height / view height), the projection kind and the caller's
// identity of the view, stable across frames and never reused for another
// view (the editor: the scene view's serial id; a shadow view:
// make_shadow_lod_key()), which matches the view's selection between frames
// (hysteresis, section 6). lod_key 0 matches nothing: the view's selection
// starts fresh every frame. A view without a Lod_view draws the template
// range of its entries (the forced level, or level 0).
//
// A shadow view's Lod_view names the color view that samples its map
// (sampling_view_key, that color view's lod_key; section 4): not part of
// is_same(); Draw_list_scene merges the sampling views of the callers that
// share the view. 0 for a color view, never 0 for a shadow view.
class Lod_view
{
public:
    // Bitwise equal (the same selection inputs; sampling_view_key is not
    // compared).
    [[nodiscard]] auto is_same(const Lod_view& other) const -> bool;

    glm::vec3      origin           {0.0f};
    float          projection_scale {0.0f};
    Lod_projection projection       {Lod_projection::perspective};
    uint64_t       lod_key          {0};
    uint64_t       sampling_view_key{0};
};

// How a shadow view selects its casters' levels (doc/plans/lod_gpu_selection.md
// section 4), decided by the frame's classification: none for a view
// without a Lod_view (or a color view, or a frame whose selection is not
// active); select: every sampling color view has a LOD column, a caster
// inside one of their frustums takes the finest of their levels, any other
// caster the shadow view's own selection; template_range: some sampling
// view has no LOD column (its receivers draw the template range), so the
// shadow view draws the template range too and has no column.
enum class Lod_shadow_mode : uint8_t
{
    none           = 0,
    select         = 1,
    template_range = 2
};

[[nodiscard]] auto c_str(Lod_shadow_mode mode) -> const char*;

// Whether the levels of a view's LOD column changed since the frame before
// (Draw_list_scene::get_lod_column_change(), the shadow map cache's level
// test, doc/plans/lod_gpu_selection.md section 4): none: the view has no
// column (it draws the template range); unchanged: every entry of the
// column's purpose holds the level it held in the matched column of the
// frame right before; changed: some entry's level differs, or the column
// had no previous column (a fresh selection).
enum class Lod_column_change : uint8_t
{
    none      = 0,
    unchanged = 1,
    changed   = 2
};

[[nodiscard]] auto c_str(Lod_column_change change) -> const char*;

// The tests of one culling view (Draw_list_scene::add_cull_view(),
// add_point_light_cull_views()): what the classification lanes
// (cull_lanes.hpp) test the entries' bounds against. A planes view with no
// planes keeps every box (Draw_list_scene::get_cull_view_tests() of
// Cull_view::none).
class Cull_view_tests
{
public:
    // Bitwise equal tests (the same boxes pass).
    [[nodiscard]] auto is_same(const Cull_view_tests& other) const -> bool;

    // The view's potentially visible set query box (doc/plans/pvs.md
    // "Runtime consumption"): world-space min and max, empty when max < min
    // on any axis (the default; a view without PVS culling).
    [[nodiscard]] auto has_pvs_query() const -> bool;

    Draw_purpose             purpose    {Draw_purpose::color};
    Cull_view_kind           kind       {Cull_view_kind::planes};
    uint32_t                 plane_count{0}; // planes only
    std::array<glm::vec4, 6> planes     {};  // planes only
    Cull_sphere              sphere     {};  // cube_face only
    uint32_t                 cube_face  {0}; // cube_face only: 0..5 for +X -X +Y -Y +Z -Z
    glm::vec3                pvs_query_min{ 0.0f}; // planes only
    glm::vec3                pvs_query_max{-1.0f}; // planes only
    // The view's level of detail selection inputs (a planes view, and each
    // of the six faces of a point light; not part of is_same(), which
    // compares the tests), none for a view without.
    std::optional<Lod_view>  lod_view   {};
    // A shadow view's casters: part of its identity, not of is_same().
    erhe::Item_filter        caster_filter{shadow_caster_filter};
};

// The level of detail counts of the entries one pass drew
// (doc/plans/lod_gpu_selection.md section 5): per level, the entries drawn
// at that level and the triangles they drew (index_count / 3 of the drawn
// range). An entry without a LOD column of its view, or without a chain,
// counts at the level of its template range (cull_lanes::
// get_lod_template_level(): the forced level clamped to the chain, or 0).
class Lod_level_counts
{
public:
    static constexpr std::size_t level_count{8}; // erhe::primitive::max_lod_levels

    void add(const Lod_level_counts& other)
    {
        for (std::size_t level = 0; level < level_count; ++level) {
            entries  [level] += other.entries  [level];
            triangles[level] += other.triangles[level];
        }
    }

    std::array<uint32_t, level_count> entries  {};
    std::array<uint64_t, level_count> triangles{};
};

class Draw_statistics
{
public:
    std::size_t draw_list_count{0}; // lists that produced at least one draw
    std::size_t entry_count    {0}; // entries drawn (after flag filtering and culling)
    std::size_t draw_call_count{0}; // multi-draw submissions (chunks)
    std::size_t culled_count   {0}; // entries passing the filter but outside the view frustum
    // The drawn entries per level of detail, counted by the CPU command
    // writer (Draw_indirect_buffer::update(Draw_list, ...)).
    Lod_level_counts lod_counts{};
    // The draws used GPU-generated commands: entry_count, culled_count and
    // lod_counts are not counted on the CPU (they arrive with the retired
    // frame's count readback).
    bool        gpu_generated  {false};
    // A USE_WIND shadow list drew entries (GPU-generated commands: had any to draw).
    bool        wind_casters   {false};
};

// Resolved shader stages for one color view configuration (R19), overdraw
// counting (the OVERDRAW axis, Draw_color_parameters::overdraw), shader
// debug mode (the SHADER_DEBUG axis, Draw_color_parameters::shader_debug)
// and sub-variant (Draw_color_parameters::sub_variant).
class Draw_list_color_resolution
{
public:
    uint16_t                                        multiview_count{0}; // key value: 0 single view, N >= 2 multiview
    Overdraw_count                                  overdraw       {Overdraw_count::off};
    Shader_debug                                    shader_debug   {Shader_debug::none};
    Color_sub_variant                               sub_variant    {Color_sub_variant::standard};
    uint64_t                                        weight_serial  {0}; // Overdraw_count::cost: Shader_variant_cache::get_overdraw_weight_serial()
    Shader_variant_resolution                       resolution     {}; // acquired; released where the resolution is dropped
};

// A pipeline variant a draw of a list could not create; tried again after a reload of its stages.
class Draw_list_failed_pipeline
{
public:
    const erhe::graphics::Base_render_pipeline* base         {nullptr};
    const erhe::graphics::Shader_stages*        shader_stages{nullptr};
    uint64_t                                    variant_key  {0}; // Base_render_pipeline::get_variant_key()
    uint64_t                                    reload_serial{0};
};

// Resolved shader stages of one draw list (R17): color per view
// configuration (invalidated wholesale by an environment configuration
// change, R18), shadow per sub-variant and for a color list the PVS bake's
// sub-variants (neither has environment axes). Each holds the
// Shader_variant_cache::acquire() result of its key. Owned by the render
// phase (Draw_list_scene keeps one per list index) and filled lazily on the
// first draw of each (view configuration, sub-variant); the variant listener
// updates them where no render phase runs (doc/erhe/draw_list_renderer.md
// "Shader resolutions").
class Draw_list_resolutions
{
public:
    // Draw_list::identity of the list these were resolved for; a different
    // identity at the same list index (after a rebuild) clears them.
    uint64_t                                          identity{0};
    std::vector<Draw_list_color_resolution>           color;
    // A slot is resolved when its variant is not null.
    std::array<
        Shader_variant_resolution,
        static_cast<std::size_t>(Shadow_sub_variant::count)
    >                                                 shadow{};
    std::array<
        Shader_variant_resolution,
        static_cast<std::size_t>(Pvs_sub_variant::count)
    >                                                 pvs{};
    // Set when a resolution attempt failed (no variant); avoids re-logging
    // and re-trying every frame.
    bool                                              color_failed {false};
    bool                                              shadow_failed{false};
    bool                                              pvs_failed   {false};
    std::vector<Draw_list_failed_pipeline>            failed_pipelines; // of draw_color() and draw_shadow()
};

// The world AABBs of a list's entries in SoA form, parallel to
// Draw_list::entries (appended and swap-removed together): the center and
// the half extents, one array per component, so the per-frame
// classification reads each component contiguously over consecutive entries
// (the lane-wise layout a views-outside, entries-inside loop vectorizes
// over, doc/plans/culling.md phase 2). center and extent are computed
// exactly as erhe::math::aabb_in_convex_volume() computes them from the box.
// An entry without bounds (an invalid AABB: skinned objects carry none)
// stores a negative extent_x and passes every view. max_axis_scale is the
// largest axis scale of the entry's world_from_node (level of detail
// selection, doc/plans/lod_gpu_selection.md section 3), written with the
// box by the same registration and transform hooks (set_max_axis_scale());
// 0 for an entry appended by a resize and for the change boxes.
class Draw_list_bounds
{
public:
    // Entries appended by a resize have no bounds (negative extent).
    void resize(std::size_t count);
    void set   (std::size_t index, const erhe::math::Aabb& aabb);
    void set_max_axis_scale(std::size_t index, float max_axis_scale);
    // Swap-remove support: copies entry from over entry to.
    void move  (std::size_t from, std::size_t to);
    // assign() of every array, reusing the capacity this copy already has.
    void assign(const Draw_list_bounds& source);
    // The one definition of the no-bounds sentinel: 1 for an entry whose
    // extent_x marks it as having no bounds, 0 otherwise (a flag, not a bool,
    // so the culling lane loop that uses it vectorizes under MSVC).
    [[nodiscard]] static auto get_unbounded_flag(const float extent_x) -> uint32_t { return (extent_x >= 0.0f) ? 0u : 1u; }

    std::vector<float> center_x;
    std::vector<float> center_y;
    std::vector<float> center_z;
    std::vector<float> extent_x;
    std::vector<float> extent_y;
    std::vector<float> extent_z;
    std::vector<float> max_axis_scale;
};

// What changed in the draw lists of one publish since the publish before it
// (Draw_list_scene::get_published_content_changes()).
class Draw_list_content_changes
{
public:
    // Process-unique per Draw_list_scene: serials of different scenes are
    // unrelated.
    uint64_t                scene_instance{0};
    // The content serial of the publish and of the publish before it.
    uint64_t                serial        {0};
    uint64_t                base_serial   {0};
    // A change that names no boxes: every view is reached.
    bool                    unbounded     {false};
    // The old and new bounds of the changed entries. The pointers and spans
    // point into the frame's published slot: valid during that frame's
    // render phase only.
    const Draw_list_bounds* changed_bounds{nullptr};
    // Flags changes: the bounds of the entries whose flags changed, and per
    // box the flags before and after. A pass whose filter gives the same
    // answer for both draws the same entries.
    const Draw_list_bounds*   flag_changed_bounds{nullptr};
    std::span<const uint64_t> flag_changed_old_bits{};
    std::span<const uint64_t> flag_changed_new_bits{};
    // Skinned objects' posed bounds (old and new pose, added, removed,
    // flags): their entries are never culled, so a pass draws whatever of
    // them its clip volume holds. A box reaches a pass when its clip volume
    // may hold some of it (a cube face: the octant and the sphere through
    // the face frustum's far corners instead of the range sphere).
    const Draw_list_bounds*   skinned_changed_bounds{nullptr};
};

// A group of entries that share one Draw_list_key and can therefore be
// drawn with one pipeline, one buffer bind and one multi-draw
// (doc/erhe/draw_list_renderer.md R13/R14). Owned by
// Draw_list_scene; entries are appended on registration and swap-removed on
// unregistration (Draw_list_scene patches the moved entry's owner record).
//
// The same type is the working copy the prepare phase maintains and the
// copy one frame-in-flight slot publishes for the render phase
// (Draw_list_scene::publish, doc/erhe/draw_list_renderer.md section 9.3):
// the render phase reads only a published copy. The resolved shader stages
// are not part of a list; the render phase caches them per list identity.
class Draw_list
{
public:
    Draw_list_key                                     key;
    std::vector<Draw_list_entry>                      entries;
    // Normative CPU copy of the per-primitive GPU record of every entry
    // (doc/erhe/draw_list_performance_improvements.md): entries.size() records of
    // Draw_list_scene::get_primitive_record_stride() bytes each, in the exact
    // Primitive_interface::primitive_struct layout, parallel to entries
    // (swap-removed together). Written at registration and kept current by
    // the transform / refresh / bounds hooks and the joint slot sync;
    // Primitive_buffer::update(Draw_list, ...) memcpys them per pass and only
    // patches the pass-dependent color / size fields.
    std::vector<std::byte>                            primitive_records;
    // The entries' world AABBs (Draw_list_entry::world_aabb) in SoA form,
    // parallel to entries; written by the same registration, transform and
    // bounds hooks and published with the entries. The render phase
    // classifies them against the frame's culling views.
    Draw_list_bounds                                  bounds;
    // The entries' potentially visible set columns (doc/plans/pvs.md
    // "Runtime consumption"), parallel to entries: the column of the
    // Draw_list_scene's database the entry's identity (mesh glTF uid,
    // mesh_primitive_index) names, or erhe::scene::Pvs_database::
    // untracked_column. Written at registration and when a database is set,
    // published with the bounds.
    std::vector<uint32_t>                             pvs_columns;
    // Unique per list creation within a Draw_list_scene (a rebuild creates
    // new lists, possibly at the same indices): what the render phase's
    // resolution cache is keyed on.
    uint64_t                                          identity{0};
    // Change serial: on the working copy, the value of the scene's serial
    // counter at the last change of key, entries or records (never 0); on a
    // published copy, the working copy's serial it was copied at.
    uint64_t                                          serial  {0};
};

} // namespace erhe::scene_renderer
