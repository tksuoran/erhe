#pragma once

#include "tools/mesh_component_selection.hpp" // Mesh_component_mode
#include "tools/vertex_walk.hpp"
#include "transform/rotate_rings.hpp"

#include "erhe_geometry/normal_style.hpp"
#include "erhe_renderer/primitive_renderer.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace erhe::geometry { class Geometry; class Weld_state; }
namespace erhe::scene    { class Mesh; }

namespace editor {

class App_context;
class Render_context;
class Scene_root;
class Scene_view;
class Weld_state_cache;

enum class Frame_vector_kind : unsigned int
{
    normal    = 0,
    tangent   = 1,
    bitangent = 2
};
inline constexpr std::size_t c_frame_vector_kind_count = 3;

enum class Frame_vector_strength : unsigned int
{
    other    = 0, // dimmed
    selected = 1,
    hovered  = 2  // and not selected
};
inline constexpr std::size_t c_frame_vector_strength_count = 3;

[[nodiscard]] auto c_str(Frame_vector_kind kind) -> const char*;
[[nodiscard]] auto c_str(Frame_vector_strength strength) -> const char*;

enum class Hover_vectors : unsigned int
{
    hidden = 0,
    shown  = 1
};

// Which tips can be dragged; the gizmos can unless none can.
enum class Draggable_tips : unsigned int
{
    none     = 0,
    selected = 1,
    all      = 2
};

// A frame gizmo, by the corner whose frame it shows.
class Frame_gizmo_id
{
public:
    [[nodiscard]] auto operator==(const Frame_gizmo_id&) const -> bool = default;

    const erhe::scene::Mesh* mesh           {nullptr};
    std::size_t              primitive_index{0};
    GEO::index_t             corner         {GEO::NO_INDEX};
};

// The view the vectors are drawn for.
class Frame_overlay_view
{
public:
    const Scene_root* scene_root     {nullptr};
    Hover_vectors     hover_vectors  {Hover_vectors::hidden};
    Draggable_tips    draggable_tips {Draggable_tips::none};
    std::optional<Frame_gizmo_view> gizmos;       // none: lines in their place
    std::optional<Frame_gizmo_id>   dragged_gizmo; // Mesh_frame_gizmo_tool draws it
};

// One drawn vector. The mesh and the corners are valid until the overlay changes.
class Frame_vector
{
public:
    const erhe::scene::Mesh*      mesh           {nullptr};
    std::size_t                   primitive_index{0};
    std::span<const GEO::index_t> corners;       // which share the vector, ascending
    Frame_vector_kind             kind           {Frame_vector_kind::normal};
    Frame_vector_strength         strength       {Frame_vector_strength::other};
    glm::vec3                     start          {0.0f}; // world space
    glm::vec3                     tip            {0.0f};
    glm::vec3                     normal         {0.0f}; // of the frame, as shown
};

// The rotation gizmo of a selected normal (doc/editor/transform.md "Frame gizmos"), as drawn in a view.
class Frame_gizmo
{
public:
    Frame_gizmo_id                id;
    std::span<const GEO::index_t> corners;          // which share the normal, ascending; valid until the overlay changes
    glm::vec3                     center{0.0f};     // world space
    glm::mat3                     axes  {1.0f};     // by Frame_vector_kind, unit and square; the bitangent with the handedness
    float                         handedness{1.0f};
    float                         radius    {0.0f};
    bool                          is_blocked{false}; // the mesh takes no edit
};

[[nodiscard]] auto make_rings(const Frame_gizmo_view& view, const Frame_gizmo& gizmo) -> Rotate_rings;

// A ring of a gizmo under the pointer.
class Frame_gizmo_ring
{
public:
    Frame_gizmo       gizmo;
    Frame_vector_kind axis    {Frame_vector_kind::normal}; // the ring turns about it
    glm::vec3         position{0.0f};                      // on the ring
};

// Changes with everything a pick reads of the overlay and of the nodes it draws on.
class Frame_pick_stamp
{
public:
    [[nodiscard]] auto operator==(const Frame_pick_stamp&) const -> bool = default;

    std::uint64_t changes        {0};
    std::size_t   blocked_targets{0}; // a lock announces no change
};

// The pointer in a view and all else that a pick of a tip or a ring depends on. The pointer reports no change, so it is
// compared each frame.
class Frame_pick
{
public:
    [[nodiscard]] auto operator==(const Frame_pick&) const -> bool = default;

    const Scene_view*               scene_view     {nullptr};
    glm::mat4                       clip_from_world{1.0f};
    glm::vec2                       half_viewport  {0.0f}; // pixels
    glm::vec3                       ray_origin     {0.0f};
    glm::vec3                       ray_direction  {0.0f}; // unit
    std::optional<float>            content_t;             // where the ray meets the content
    Frame_pick_stamp                stamp;
    Draggable_tips                  draggable_tips {Draggable_tips::none};
    std::optional<Frame_gizmo_view> gizmos;
};

class Frame_overlay_statistics
{
public:
    std::array<std::array<std::size_t, c_frame_vector_kind_count>, c_frame_vector_strength_count> vectors{}; // by strength and kind
    std::size_t   selected_left_out{0}; // by the cap
    std::size_t   other_left_out   {0};
    std::size_t   gizmos           {0};
    std::size_t   gizmos_left_out  {0};
    std::uint64_t list_rebuilds    {0};
    std::uint64_t hover_rebuilds   {0};
    std::uint64_t corner_updates   {0};
    std::uint64_t tip_scans        {0};
    std::uint64_t ring_scans       {0};
};

// The component under the pointer; no mesh: none.
class Hovered_component
{
public:
    std::shared_ptr<erhe::scene::Mesh>        mesh;
    std::size_t                               primitive_index{0};
    std::shared_ptr<erhe::geometry::Geometry> geometry;
    GEO::index_t                              vertex{GEO::NO_INDEX}; // the nearest one, in every mode
    GEO::index_t                              corner{GEO::NO_INDEX};
    GEO::index_t                              facet {GEO::NO_INDEX};
    Mesh_edge_key                             edge  {GEO::NO_INDEX, GEO::NO_INDEX};
};

enum class Focus_change : unsigned int
{
    none  = 0,
    moved = 1 // get_focus_vertex() is another one
};

// The normals, tangents and bitangents drawn in the component modes (doc/editor/mesh_component_selection.md
// "Frame vectors"). Main thread only.
class Mesh_frame_overlay
{
public:
    // Selected and other vectors drawn at most; those of the one hovered component come on top.
    static constexpr std::size_t c_max_vectors = 8192;
    // The selected normals nearest to the point last hovered; the others keep their lines.
    static constexpr std::size_t c_max_gizmos  = 64;

    Mesh_frame_overlay(App_context& context, const Mesh_component_selection& selection, Weld_state_cache& weld_states);

    // The change sites. The lists are made again at the next use.
    void on_lists_changed   (); // the selection, the mode, a display setting or the welded corners
    void on_geometry_changed(const erhe::scene::Mesh& mesh);
    void on_geometry_changed(const erhe::geometry::Geometry& geometry);
    auto set_hover          (const Hovered_component& hover) -> Focus_change;

    // The points or frames of these corners changed in place, the welded groups did not: rewrites their drawn vectors.
    void update_corners(const erhe::geometry::Geometry& geometry, std::span<const GEO::index_t> corners);

    void render     (const Render_context& context, const Frame_overlay_view& view);
    void get_vectors(const Frame_overlay_view& view, std::vector<Frame_vector>& out_vectors); // clears and fills

    // The tip under the pointer: the nearest one on the screen, one the content covers only when no other is there and never
    // a dimmed one. Within radius pixels, less for a vector that is short on the screen.
    [[nodiscard]] auto pick_tip(const Frame_overlay_view& view, const Frame_pick& pick, float radius) -> std::optional<Frame_vector>;
    [[nodiscard]] auto get_pick_stamp() const -> Frame_pick_stamp;

    void get_gizmos(const Frame_overlay_view& view, std::vector<Frame_gizmo>& out_gizmos); // clears and fills
    // Some live selected normal has a gizmo.
    [[nodiscard]] auto has_gizmos() -> bool;
    // The ring under the pointer, within radius pixels, chosen as a tip is.
    [[nodiscard]] auto pick_ring (const Frame_overlay_view& view, const Frame_pick& pick, float radius) -> std::optional<Frame_gizmo_ring>;
    // Its indices; the pointers are empty.
    [[nodiscard]] auto get_hover_element() const -> const Hovered_component& { return m_hover_element; }
    [[nodiscard]] auto is_hovered       (const erhe::scene::Mesh& mesh, std::size_t primitive_index) const -> bool;

    [[nodiscard]] auto get_statistics() -> Frame_overlay_statistics;
    [[nodiscard]] auto is_capped     () const -> bool; // the current lists leave vectors out

    // The point last hovered on the geometry: what is shown around when a cap leaves something out.
    [[nodiscard]] auto get_focus_vertex(const erhe::geometry::Geometry& geometry) const -> std::optional<GEO::index_t>;

private:
    // What the lists read of one Geometry, kept until it changes.
    class Geometry_data
    {
    public:
        std::weak_ptr<erhe::geometry::Geometry> geometry;
        erhe::geometry::Normal_style            normal_style{erhe::geometry::Normal_style::corner_normals};
        std::vector<float>                      side_lengths;     // by corner, to the facet's next corner
        double                                  side_length_sum{0.0};
        bool                                    has_classes{false};
        std::size_t                             class_count{0};
        std::vector<GEO::index_t>               corner_classes;   // by corner: the lowest corner of its group with the same tangent
        std::vector<std::uint8_t>               marks;            // by corner, scratch: zero between uses

        [[nodiscard]] auto get_mean_side_length() const -> float;
    };

    // One or more vectors of a point with one frame.
    class Record
    {
    public:
        std::size_t  first       {0}; // in Vector_list::corners
        std::size_t  count       {0};
        unsigned int kinds       {0}; // bits, 1 << Frame_vector_kind
        bool         is_hovered  {false}; // a selected one under the pointer
        bool         is_covered  {false}; // another list draws the same vectors
        bool         has_gizmo   {false}; // in place of the normal's line
        glm::vec3    point       {0.0f};  // the rest in mesh space
        glm::vec3    normal      {0.0f};
        glm::vec3    tangent     {0.0f};
        float        handedness  {1.0f};
    };

    // The gizmo of a selected record with a normal; the frame is that of its lowest named corner, in mesh space.
    class Gizmo
    {
    public:
        std::size_t  record    {0};
        GEO::index_t corner    {GEO::NO_INDEX};
        GEO::index_t facet     {GEO::NO_INDEX};
        std::size_t  nest_index{0}; // among the gizmos of its point
        std::size_t  nest_count{1};
        glm::vec3    point     {0.0f};
        glm::vec3    normal    {0.0f};
        glm::vec3    tangent   {0.0f};
        float        handedness{1.0f};
    };

    class Vector_list
    {
    public:
        std::vector<Record>       records;
        std::vector<GEO::index_t> corners;
        std::vector<GEO::index_t> facets; // parallel to corners
        std::size_t               left_out{0};

        void clear();
    };

    class Target
    {
    public:
        std::weak_ptr<erhe::scene::Mesh>        mesh;
        std::size_t                             primitive_index{0};
        std::weak_ptr<erhe::geometry::Geometry> geometry;
        Geometry_data*                          data{nullptr};
        std::vector<GEO::index_t>               named; // the corners the selection or the hover names
        Vector_list                             selected;
        Vector_list                             others;
        std::vector<Gizmo>                      gizmos;
        std::size_t                             gizmos_left_out{0};

        [[nodiscard]] auto is_same(const Target& other) const -> bool;
        [[nodiscard]] auto is_capped() const -> bool { return (selected.left_out + others.left_out) > 0; }
        [[nodiscard]] auto is_live  (const Mesh_component_selection& selection) const -> bool;
    };

    // What a group contributes to a list, from the marks of the named corners.
    enum class Role : unsigned int
    {
        named = 0,
        rest  = 1
    };

    // The inputs of one list build.
    class Build
    {
    public:
        const erhe::geometry::Geometry&   geometry;
        const erhe::geometry::Weld_state& weld_state;
        Geometry_data&                    data;
    };

    enum class Pass : unsigned int
    {
        others      = 0,
        selected    = 1,
        highlighted = 2
    };

    [[nodiscard]] static auto get_root_width(float thickness, Pass pass) -> float;
    void update             ();
    void rebuild_lists      ();
    void rebuild_hover      ();
    void assign_gizmos      ();
    void assign_gizmos      (Target& target, std::size_t& budget);
    static void write_gizmo (const erhe::geometry::Geometry& geometry, erhe::geometry::Normal_style normal_style, Gizmo& gizmo);
    void render_gizmos      (const Render_context& context, const Frame_overlay_view& view);
    void clear_lists        ();
    [[nodiscard]] auto add_target       () -> Target&;
    [[nodiscard]] auto get_targets      () -> std::span<Target>;
    [[nodiscard]] auto get_geometry_data(const erhe::scene::Mesh& mesh, std::size_t primitive_index) -> Geometry_data&;
    [[nodiscard]] auto make_build       (Target& target, const std::shared_ptr<erhe::scene::Mesh>& mesh, const std::shared_ptr<erhe::geometry::Geometry>& geometry) -> Build;
    void compute_classes    (const Build& build);
    void set_named_marks    (const Target& target, std::uint8_t value);
    void build_named        (const Build& build, Target& target, std::size_t& budget);
    void build_rest         (const Build& build, Target& target, std::size_t& budget);
    [[nodiscard]] auto count_group(const Build& build, std::size_t group, Role role) const -> std::size_t;
    void append_group       (const Build& build, std::size_t group, Role role, Vector_list& list);
    void append_record      (const Build& build, unsigned int kinds, Vector_list& list); // of m_members
    void walk_groups        (const Build& build, GEO::index_t seed, Role role, std::size_t& budget, Vector_list& list);
    static void write_record(const erhe::geometry::Geometry& geometry, erhe::geometry::Normal_style normal_style, Vector_list& list, Record& record);

    [[nodiscard]] static auto make_vector(
        const erhe::scene::Mesh& mesh,
        const Target&            target,
        const Vector_list&       list,
        const Record&            record,
        Frame_vector_strength    strength,
        Frame_vector_kind        kind,
        const glm::vec3&         start,
        const glm::vec3&         tip,
        const glm::vec3&         normal
    ) -> Frame_vector;

    // f(target, list, record, strength, kind, start, tip, world normal)
    template <typename F>
    void for_each_vector(const Frame_overlay_view& view, Pass pass, F&& f);

    // f(gizmo)
    template <typename F>
    void for_each_gizmo(const Frame_overlay_view& view, F&& f);

    App_context&                    m_context;
    const Mesh_component_selection& m_selection;
    Weld_state_cache&               m_weld_states;

    bool                                    m_lists_dirty{false};
    bool                                    m_hover_dirty{false};
    bool                                    m_gizmos_dirty{false};
    Mesh_component_mode                     m_mode       {Mesh_component_mode::object}; // of the current lists
    std::weak_ptr<erhe::scene::Mesh>        m_hover_mesh;
    std::weak_ptr<erhe::geometry::Geometry> m_hover_geometry;
    Hovered_component                       m_hover_element; // its indices; the pointers stay empty
    std::weak_ptr<erhe::geometry::Geometry> m_focus_geometry;
    GEO::index_t                            m_focus_vertex{GEO::NO_INDEX};

    unsigned int                                m_kinds{0}; // enabled, of the current lists
    std::vector<std::unique_ptr<Geometry_data>> m_geometry_data;
    std::vector<Target>                         m_targets;  // the first m_target_count are in use, the rest keep their capacity
    std::size_t                                 m_target_count{0};
    Target                                      m_hover_target;
    std::uint64_t                               m_list_rebuilds {0};
    std::uint64_t                               m_hover_rebuilds{0};
    std::uint64_t                               m_corner_updates{0};
    std::uint64_t                               m_tip_scans     {0};
    std::uint64_t                               m_ring_scans    {0};
    std::uint64_t                               m_revision      {0}; // counts every change of what is drawn

    // Scratch, capacity kept
    Vertex_walk                                    m_walk;
    std::vector<GEO::index_t>                      m_members;
    std::vector<GEO::index_t>                      m_member_facets;
    std::vector<std::uint8_t>                      m_group_marks;
    std::vector<std::pair<float, std::size_t>>        m_gizmo_records;  // by squared distance to the focus
    std::vector<std::pair<GEO::index_t, std::size_t>> m_gizmo_vertices;
    std::array<std::vector<erhe::renderer::Line>, 4> m_lines; // by color
    std::array<std::vector<glm::vec3>, 4>            m_line_normals;
};

} // namespace editor
