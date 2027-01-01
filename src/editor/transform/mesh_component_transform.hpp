#pragma once

#include "transform/component_edit_limit.hpp"
#include "transform/live_vertex_writer.hpp"
#include "transform/mesh_component_extrude.hpp"
#include "transform/mesh_edit_target.hpp"

#include "erhe_geometry/corner_frame.hpp"
#include "erhe_math/aabb.hpp"
#include "erhe_scene/mesh.hpp"

#include <geogram/basic/numeric.h>
#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace erhe           { class Item_base; class Item_host; }
namespace erhe::geometry { class Geometry; }

// Generated in config/generated/mesh_transform_mode.hpp (global scope, fixed underlying
// type). Forward-declared here so this header can hold the captured mode by value without
// pulling in the generated header.
enum class Mesh_transform_mode : unsigned int;

namespace erhe::scene_renderer { class Mesh_memory; }
namespace erhe::primitive      { class Primitive_render_shape; }

namespace editor {

enum class Mesh_component_mode;

class App_context;
class Corner_texcoord_change;
class Transform_tool_shared;
class Viewport_scene_view;

// The one-scalar component edits of doc/plans/mesh_modeling.md section 4.6 (D4):
// the scalar path of Mesh_component_transform.
enum class Scalar_edit_kind : unsigned int {
    edge_slide   = 0, // the vertices of the selected edge loops slide along their rails
    vertex_slide = 1, // each selected vertex slides toward one of its neighbours
    inset        = 2, // the inset vertices of a topology step move by thickness and depth
    bevel        = 3  // the boundary vertices of a bevel topology step move by the amount
};

[[nodiscard]] auto c_str(Scalar_edit_kind kind) -> const char*;

// One step of a scalar edit (Mesh_component_transform::apply_scalar()).
class Scalar_input
{
public:
    // Edge slide: [-1, 1] when clamped, positive toward the first rail side,
    // negative toward the second. Vertex slide: [0, 1] when clamped, 1 lands
    // on the chosen neighbour. Inset: the thickness, bevel: the amount (mesh units); both stop at the limit of the topology step.
    float     factor {0.0f};
    // Inset only: the depth (mesh units).
    float     depth  {0.0f};
    // Every vertex moves the same distance: the factor times the active
    // vertex's rail (edge slide) or edge (vertex slide) length.
    bool      even   {false};
    // With even: that distance is measured from the far end of each rail.
    bool      flipped{false};
    // Off: the factor is not clamped; the edge slide keeps the side of the
    // last clamped step (extrapolates) and the vertex slide neighbours freeze.
    bool      clamp  {true};
    // Vertex slide only: when non-zero and clamped, each vertex re-picks the
    // neighbour whose direction has the largest dot product with this
    // (world space) direction before the step.
    glm::vec3 drag_direction_world{0.0f};
};

// The active slide vertex projected into a viewport (pixels, the space of
// Viewport_scene_view::project_to_viewport()): the start position and, for
// edge slide, the two rail ends; for vertex slide side_a is the chosen
// neighbour and side_b equals origin. A zero rail projects onto origin.
class Slide_screen_frame
{
public:
    glm::vec2 origin{0.0f};
    glm::vec2 side_a{0.0f};
    glm::vec2 side_b{0.0f};
};

// The topology step run again from the `before` geometry with the final values and its clamp, and what is selected on it.
class Scalar_rebuild
{
public:
    std::shared_ptr<erhe::geometry::Geometry> geometry;
    std::set<GEO::index_t>                    vertices;
    std::set<GEO::index_t>                    facets;
    std::set<Mesh_edge_key>                   edges;
};

// A topology step a caller built and swapped in before a scalar edit (loop cut,
// inset, doc/editor/mesh_modeling.md): begin_scalar() then edits only this mesh
// primitive, commit() queues one Fork_geometry_operation from `before` to the
// edited result (labelled `description`), and cancel() swaps `before` back and
// restores `mode_before`, so the whole gesture is one undo entry or nothing.
class Scalar_topology_step
{
public:
    std::shared_ptr<erhe::scene::Mesh> mesh           {};
    std::size_t                        primitive_index{0};
    erhe::scene::Mesh_primitive        before         {}; // the primitive before the topology step
    erhe::scene::Mesh_primitive        after          {}; // the swapped-in primitive the edit runs on
    std::string                        description    {};
    Mesh_component_mode                mode_before    {};

    // Scalar_edit_kind::inset and bevel: the vertices the edit moves (indices
    // into the `after` geometry) and, parallel to them, their mesh-local
    // thickness (bevel: amount) and depth directions; a vertex sits at its
    // start position plus thickness times its direction plus depth times its
    // depth direction (bevel: the depth directions are zero).
    std::vector<GEO::index_t>          inset_vertices        {};
    std::vector<glm::vec3>             inset_directions      {};
    std::vector<glm::vec3>             inset_depth_directions{};

    // Inset and bevel: the limit of the factor at depth 0, and for an inset, whose depth changes it, a way to
    // ask it for another depth (doc/editor/transform.md "Limit of a drag").
    Component_edit_limit                               limit         {};
    std::function<Component_edit_limit(float depth)>   limit_at_depth{};
    // Where the clamp of the commit ends a factor over the limit at this depth: the limit, or just short of it.
    // Asked when the factor first gets that near at a depth.
    std::function<float(float limit, float depth)>     stop_at_limit {};

    // Optional. commit() calls it with the last Scalar_input and commits what it returns instead of the
    // edited geometry (doc/editor/transform.md "Scalar edits"). A null geometry falls back to the edited one.
    std::function<Scalar_rebuild(const Scalar_input&)> rebuild{};
};

// Drives the transform gizmo when a mesh component selection (vertex/edge/face) is
// active. The selection can span multiple meshes (one Group per live selection
// entry); the gizmo anchors to the combined centroid of all selected components and
// applies its world-from-anchor delta to each group's geometry vertices through that
// group's own node transform.
//
// Two-tier update:
//   - update_anchor(): each idle frame, recompute the affected vertices + combined
//     centroid and place the gizmo anchor (sets Transform_tool_shared::component_mode).
//   - begin()/apply()/commit(): during a drag or numeric edit, snapshot each group's
//     vertices once (begin), write moved positions and the frames turned with them into
//     the geometry + GPU vertex buffers each update (apply), and on release queue a
//     Move_mesh_vertices_operation per group (wrapped in a Compound_operation when more
//     than one) that does the authoritative rebuild and provides undo/redo (commit).
//
// Scalar path (doc/editor/transform.md "Scalar edits"): begin_scalar() builds the
// slide data of one Scalar_edit_kind, apply_scalar() places the vertices for one
// factor, commit() queues the same Move_mesh_vertices_operation (carrying the
// re-interpolated corner texcoords of a slide) and cancel() restores the drag-start
// state without queueing anything. While the transform mode is edge_slide /
// vertex_slide, begin() takes the scalar path too and apply() maps the gizmo
// translation to the factor.
class Mesh_component_transform
{
public:
    auto update_anchor(App_context& context, Transform_tool_shared& shared) -> bool;
    void begin        (App_context& context);
    // Returns the anchor the edit is at: updated_world_from_anchor, or short of it where the edit has a limit.
    auto apply        (App_context& context, Transform_tool_shared& shared, const glm::mat4& updated_world_from_anchor) -> glm::mat4;
    void commit       (App_context& context);

    // Restores the drag-start state of the active edit (positions, the before
    // primitive of an extruded or forked group - which makes the pre-edit
    // selection entry live again - and the GPU buffers) and queues nothing.
    // No-op when no edit is active.
    void cancel       (App_context& context);

    // Scalar path. begin_scalar() returns false (and leaves no edit active)
    // when the selection cannot slide: edge slide needs every selected vertex
    // on one or two selected edges and every selected edge manifold or
    // boundary; vertex slide needs a neighbour for every selected vertex;
    // inset needs a topology_step with inset vertices (the selection is not
    // read: the step names the vertices and their directions). The
    // active slide vertex is the first one until select_active_slide_vertex()
    // picks another. With a topology_step the edit covers that mesh
    // primitive only and commits / cancels the step with it.
    auto begin_scalar (App_context& context, Scalar_edit_kind kind, const Scalar_topology_step* topology_step = nullptr) -> bool;
    void apply_scalar (App_context& context, const Scalar_input& input);

    // Pointer drags: the slide vertex nearest to position_in_viewport becomes
    // the active one, and edge slide loops whose projected rail direction
    // opposes the active vertex's swap sides. False when nothing projects.
    auto select_active_slide_vertex(const Viewport_scene_view& view, glm::vec2 position_in_viewport) -> bool;
    // Vertex slide: each vertex picks the neighbour whose projected direction
    // has the largest dot product with drag_delta_in_viewport.
    void pick_vertex_slide_neighbours(const Viewport_scene_view& view, glm::vec2 drag_delta_in_viewport);
    [[nodiscard]] auto get_active_slide_screen_frame(const Viewport_scene_view& view, Slide_screen_frame& out) const -> bool;

    [[nodiscard]] auto is_active       () const -> bool { return m_active; }
    [[nodiscard]] auto is_scalar_active() const -> bool { return m_active && m_scalar; }
    [[nodiscard]] auto get_scalar_kind () const -> Scalar_edit_kind { return m_scalar_kind; }
    // The label of the held edit that a caller began with a topology step (inset, bevel, loop cut), which its own input drives; else null.
    [[nodiscard]] auto get_held_step_label() const -> const std::string* { return (m_active && m_has_topology_step) ? &m_topology_description : nullptr; }
    // Null unless the active edit has a value with a limit (doc/editor/transform.md "Limit of a drag").
    [[nodiscard]] auto get_edit_state  () const -> const Component_edit_state* { return (m_active && m_has_edit_state) ? &m_edit_state : nullptr; }
    [[nodiscard]] auto get_slide_vertex_count() const -> std::size_t { return m_slide_vertices.size(); }
    [[nodiscard]] auto get_slide_loop_count  () const -> std::size_t { return m_slide_loop_swapped.size(); }
    // Slide / moved vertices whose position differs from the drag start.
    [[nodiscard]] auto count_moved_vertices  () const -> std::size_t;
    // True when the active edit has a group whose mesh is hosted by item_host.
    [[nodiscard]] auto references_item_host  (const erhe::Item_host* item_host) const -> bool;
    // True when the active edit has a group whose mesh is one of the items.
    [[nodiscard]] auto references_any        (const std::unordered_set<const erhe::Item_base*>& items) const -> bool;
    // True when the active edit has a group on the mesh or on the geometry.
    [[nodiscard]] auto references_geometry   (const erhe::scene::Mesh& mesh, const erhe::geometry::Geometry& geometry) const -> bool;
    // True when something else gave a mesh of the active edit another Geometry.
    [[nodiscard]] auto is_geometry_replaced  () const -> bool;

private:
    // One selected mesh+primitive's affected vertices and the transforms needed to
    // move them. The geometry is held by shared_ptr for the duration of the drag so
    // it stays the same object (keeping the selection entry live).
    class Group : public Mesh_edit_target
    {
    public:
        glm::mat4                                 world_from_node{1.0f};
        glm::mat4                                 node_from_world{1.0f};
        std::vector<GEO::index_t>                 vertices;     // unique affected
        std::vector<glm::vec3>                    before_local; // captured at begin(), parallel to vertices
        // The primitive's renderable-mesh bounding box at begin(). The drag
        // grows the live box from every written position (so the bounds
        // consumers - shadow fit, culling, framing - see the moved
        // geometry); cancel of an in-place edit restores this.
        erhe::math::Aabb                          before_bounding_box;
        // The renderable mesh's per-joint boxes at begin() (skinned meshes;
        // update_group_bounds() grows them with the dragged vertices), restored with
        // before_bounding_box on cancel. Assigned at begin(), capacity kept.
        std::vector<erhe::math::Aabb>             before_joint_bounding_boxes;

        // Live writes: the index of the group's entry in m_geometry_edits and the build it
        // writes (null: an earlier group writes the same one, or there is none).
        std::optional<std::size_t>                               geometry_edit;
        std::shared_ptr<erhe::primitive::Primitive_render_shape> live_render_shape;
        Live_vertex_writer                                       vertex_writer;

        // Extrude-along-normal only: per moved vertex, the unit direction it slides along,
        // in WORLD space (parallel to `vertices`) - its disjoint subset's average normal
        // (group-normal mode) or its own original vertex normal (vertex-normal mode). The
        // drag slides each vertex along its own direction by a shared scalar amount instead
        // of applying the gizmo delta. Empty for plain move / plain extrude. With
        // normal_extrude: the world direction each vertex moves in, zero for one that stays.
        std::vector<glm::vec3>                    move_directions;

        // Faces along their normals by the library (doc/editor/transform.md "Extrude along normals").
        class Normal_extrude_state
        {
        public:
            std::shared_ptr<const erhe::geometry::Geometry> source;       // before the edit
            std::set<GEO::index_t>                          facets;       // of the source: the ones taken
            std::vector<GEO::vec3>                          directions;   // mesh space, per unit of distance, parallel to `vertices`
            std::optional<Component_edit_limit>             limits[2];    // above 0, below 0: made when the value first has the sign
            float                                           mean_scale{1.0f}; // world units per mesh unit
            float                                           distance  {0.0f}; // of the last step, mesh units
        };
        std::optional<Normal_extrude_state>       normal_extrude;

        // Extrude-on-first-move (set the first time this group is extruded during the
        // drag). The extrude builds a new Geometry (topology change), so `geometry` and
        // `vertices` are redirected to it and the commit swaps the whole primitive
        // (not an in-place vertex move).
        bool                          extruded{false};
        erhe::scene::Mesh_primitive   extrude_before; // original primitive (for undo)
        erhe::scene::Mesh_primitive   extrude_after;  // extruded primitive (for redo)
        std::optional<Extrude_walls>  extrude_walls;  // of a face extrude, until the commit

        // Scalar path: this group's slide vertices are
        // m_slide_vertices[slide_offset + i], parallel to `vertices`.
        std::size_t                   slide_offset{0};
    };

    // The live state of one Geometry, for every group on it, made by the first step that moves
    // something. The frames are captured once, so no step builds on the result of another.
    class Geometry_edit
    {
    public:
        std::shared_ptr<erhe::geometry::Geometry> geometry;
        std::vector<GEO::index_t>                 vertices;     // of its groups, ascending, each once
        std::vector<glm::vec3>                    before_local; // parallel to vertices
        erhe::geometry::Frame_carry               frames;
        std::vector<GEO::index_t>                 corners;      // whose points, facets or frames the edit changes
        bool                                      is_extruded{false}; // built by an extrude or a topology step
        std::optional<GEO::index_t>               first_wall_facet;   // of a group with normal_extrude: the facets from here on are its walls
    };

    // One vertex of a scalar edit. Edge slide: side[0] / side[1] are the
    // world-space offsets from the start position to the two rail ends (zero:
    // no rail on that side) and loop indexes m_slide_loop_swapped. Vertex
    // slide: the candidate neighbours are the world-space offsets
    // m_slide_neighbours[neighbour_begin, neighbour_begin + neighbour_count)
    // and side[0] is the chosen one.
    class Slide_vertex
    {
    public:
        std::size_t  group          {0};
        GEO::index_t vertex         {0};
        glm::vec3    start_world    {0.0f};
        glm::vec3    side[2]        {glm::vec3{0.0f}, glm::vec3{0.0f}};
        std::size_t  loop           {0};
        std::size_t  neighbour_begin{0};
        std::size_t  neighbour_count{0};
    };

    // Resolve the live component-selection entries into editable groups (one per
    // single-geometry, in-scene mesh; only the step's mesh primitive when
    // topology_step is set). Returns false when no editable target exists.
    auto gather(App_context& context, const Scalar_topology_step* topology_step = nullptr) -> bool;

    // Snapshot the drag-start state of every group (transforms, before_local)
    // and take the optimization holds. Shared by begin() and begin_scalar().
    void capture_start();

    // Builds the slide data of one group (section 4.6) from its live selection
    // entry and redirects group.vertices to the slide vertices; false when the
    // selection cannot slide.
    auto build_edge_slide  (App_context& context, std::size_t group_index) -> bool;
    auto build_vertex_slide(App_context& context, std::size_t group_index) -> bool;
    auto build_inset       (std::size_t group_index, const Scalar_topology_step& topology_step) -> bool;
    auto build_scalar      (App_context& context, Scalar_edit_kind kind, const Scalar_topology_step* topology_step) -> bool;
    // Inset: each inset vertex at start + thickness * direction + depth * depth direction.
    void apply_inset       (App_context& context, const Scalar_input& input);
    // Inset and bevel: stops the factor at the limit of the depth and tells it.
    void limit_scalar      (Scalar_input& input);
    // World-space orientation of the loops against the active vertex's rails.
    void align_slide_loops_world();
    // The factor a gizmo translation maps to (slide transform modes).
    [[nodiscard]] auto factor_from_translation(const glm::vec3& translation) -> float;
    // Every vertex slide vertex picks the neighbour nearest in direction.
    void pick_vertex_slide_neighbours_world(const glm::vec3& direction);

    // Fork-on-first-move of every group whose geometry is shared (fork mode).
    void fork_shared_groups(App_context& context);
    // Makes m_geometry_edits and finds the GPU vertices of every group. No-op after the first call.
    void begin_live_writes(App_context& context);
    // After the positions of every group are in the geometry: writes the frames of `state` into it,
    // then positions and frames into every GPU copy, as the commit's rebuild would.
    void write_live_state(App_context& context, erhe::geometry::Frame_carry_state state);
    void write_frames    (Geometry_edit& edit, erhe::geometry::Frame_carry_state state);
    // The drawn frame vectors follow what was written.
    static void announce_corners(App_context& context, const Geometry_edit& edit);
    // Grows the bounds of the group's build with the vertices of its geometry edit.
    static void update_group_bounds(const Group& group, const Geometry_edit& edit);
    // The group's mesh re-reads its primitive bounds (Mesh::notify_primitive_bounds_changed).
    static void notify_group_bounds(const Group& group);
    // Re-samples the corner texcoords of the facets around the slid vertices at
    // their new positions (section 4.6 "correct UVs") into out.
    void collect_corrected_texcoords(const Geometry_edit& edit, std::vector<Corner_texcoord_change>& out);
    // Puts the positions, frames, GPU vertices and bounds the drag wrote back to their state at begin().
    // An extruded geometry is left as it is: cancel drops it and the commit keeps it.
    void revert_live_writes(App_context& context);
    // True when a vertex of the group is off its captured start position.
    [[nodiscard]] auto has_moved_vertex(const Group& group) const -> bool;

    // Extrude along normals by the library: gives every group its distance for the gizmo amount (world
    // units along the mean direction), stopped at the least limit, and returns the amount taken.
    [[nodiscard]] auto limit_normal_extrude(float amount) -> float;
    // The commit of a group with normal_extrude: the geometry of extrude_faces() with its clamp.
    [[nodiscard]] auto commit_normal_extrude_group(const Group& group, erhe::primitive::Normal_style normal_style, std::set<GEO::index_t>& out_selected_facets) const -> std::shared_ptr<erhe::geometry::Geometry>;
    // The frames of `state` as the drag shows them, into attributes of the same topology.
    void write_frames_to(const Geometry_edit& edit, erhe::geometry::Mesh_attributes& attributes, erhe::geometry::Frame_carry_state state) const;

    // Build an extruded copy of this group's geometry (duplicate the selection
    // boundary, bridge with new faces), swap it onto a new primitive for this mesh,
    // and redirect the group + its component-selection entry + its moved-vertex set to
    // the extruded copy. Deferred to the first real move. In a
    // normal extrude mode (group / vertex), also fills group.move_directions (world-space
    // per-vertex normals) so apply() can slide each vertex along its own normal.
    void extrude_group(App_context& context, Group& group);

    std::vector<Geometry_edit> m_geometry_edits; // empty until something moves
    std::vector<Group>  m_groups;        // persistent scratch, cleared per gather()
    bool                m_active{false};
    bool                m_extrude{false};       // captured at begin(): mode is any Extrude (plain / group / vertex)
    Mesh_transform_mode m_transform_mode{};     // captured at begin(): the exact transform mode (value-inits to move)
    bool                m_scalar{false};        // the edit runs the scalar path (begin_scalar(), or a slide transform mode)
    Scalar_edit_kind    m_scalar_kind{Scalar_edit_kind::edge_slide};
    // Set by begin_scalar() with a topology step: the commit's undo label and
    // the mode cancel() restores.
    std::string         m_topology_description{};
    bool                m_has_topology_step{false};
    Mesh_component_mode m_topology_mode_before{};
    std::function<Scalar_rebuild(const Scalar_input&)> m_topology_rebuild{};
    Scalar_input        m_last_scalar_input{};  // of the last apply_scalar(), stopped at the limit (the rebuild's argument)
    Component_edit_limit                             m_scalar_limit{};       // inset and bevel, of m_scalar_limit_depth
    float                                            m_scalar_limit_depth{0.0f};
    std::function<Component_edit_limit(float depth)> m_scalar_limit_at_depth{};
    std::function<float(float limit, float depth)>   m_scalar_stop_at_limit{};
    bool                                             m_scalar_is_stop_asked{false}; // m_scalar_limit.stop is the library's for m_scalar_stop_depth
    float                                            m_scalar_stop_depth{0.0f};
    Component_edit_state m_edit_state;          // strings keep their capacity
    bool                 m_has_edit_state{false};
    std::size_t          m_edit_state_group{0}; // whose limit the texts tell
    bool                 m_edit_state_below{false}; // of values below 0
    std::size_t         m_slide_active{0};      // index into m_slide_vertices
    unsigned int        m_slide_last_side{0};   // edge slide: the side of the last clamped step
    bool                m_slide_neighbours_picked{false}; // vertex slide: a pick has run

    // Scalar path data, cleared and refilled per begin_scalar() (capacity kept).
    std::vector<Slide_vertex>  m_slide_vertices;
    std::vector<glm::vec3>     m_slide_neighbours;
    std::vector<std::uint8_t>  m_slide_loop_swapped;
    std::vector<glm::vec3>     m_inset_directions;       // inset: mesh-local, parallel to m_slide_vertices
    std::vector<glm::vec3>     m_inset_depth_directions; // inset: mesh-local, parallel to m_slide_vertices
    // Scalar path build scratch (cleared at use, capacity kept).
    std::vector<std::pair<GEO::index_t, GEO::index_t>> m_slide_edge_pairs;      // selected edges, both directions, sorted
    std::vector<GEO::index_t>                          m_slide_unique_vertices; // sorted
    std::vector<std::uint8_t>                          m_slide_visited;         // parallel to m_slide_unique_vertices
    std::vector<GEO::index_t>                          m_slide_loop_vertices;   // one loop, in walk order
    std::vector<GEO::index_t>                          m_slide_loop_facets;     // two side facets per loop edge
    // Commit-time "correct UVs" scratch.
    std::vector<std::pair<GEO::index_t, std::size_t>>  m_texcoord_lookup;       // (vertex, index in group), sorted
    std::vector<glm::vec2>                             m_texcoord_polygon;
    std::vector<float>                                 m_texcoord_weights;
};

}
