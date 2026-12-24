#pragma once

#include "tools/corner_mark.hpp"
#include "tools/mesh_component_selection.hpp" // Mesh_component_mode
#include "tools/vertex_walk.hpp"

#include "erhe_geometry/normal_style.hpp"
#include "erhe_renderer/primitive_renderer.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace erhe::geometry { class Geometry; class Weld_state; }
namespace erhe::scene    { class Mesh; }

namespace editor {

class App_context;
class Render_context;
class Scene_root;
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

// Which tips can be dragged. The selected and hovered ones among them have a mark.
enum class Draggable_tips : unsigned int
{
    none     = 0,
    selected = 1,
    all      = 2
};

// The view the vectors are placed for: where a separate corner's vector starts depends on the camera.
class Frame_overlay_view
{
public:
    const Scene_root* scene_root     {nullptr};
    glm::vec3         camera_position{0.0f};
    Hover_vectors     hover_vectors  {Hover_vectors::hidden};
    Draggable_tips    draggable_tips {Draggable_tips::none};
    glm::vec3         camera_right   {1.0f, 0.0f, 0.0f}; // for the tip marks
    glm::vec3         camera_up      {0.0f, 1.0f, 0.0f};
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

// The vector whose tip is dragged. It keeps the place it was grabbed at, also when its corners come apart or together.
class Held_frame_vector
{
public:
    std::weak_ptr<erhe::scene::Mesh> mesh;
    std::size_t                      primitive_index{0};
    GEO::index_t                     corner         {GEO::NO_INDEX}; // one that turns
    Frame_vector_kind                kind           {Frame_vector_kind::normal};
    Frame_vector_strength            strength       {Frame_vector_strength::selected};
    glm::vec3                        start          {0.0f}; // world space
};

// The pointer in a view, for the pick of a tip.
class Tip_pick
{
public:
    glm::mat4            clip_from_world{1.0f};
    glm::vec2            half_viewport  {0.0f}; // pixels
    glm::vec3            ray_origin     {0.0f};
    glm::vec3            ray_direction  {0.0f}; // unit
    float                radius         {0.0f}; // pixels; less for a vector that is short on the screen
    std::optional<float> content_t;             // where the ray meets the content
};

class Frame_overlay_statistics
{
public:
    std::array<std::array<std::size_t, c_frame_vector_kind_count>, c_frame_vector_strength_count> vectors{}; // by strength and kind
    std::size_t   selected_left_out{0}; // by the cap
    std::size_t   other_left_out   {0};
    std::uint64_t list_rebuilds    {0};
    std::uint64_t hover_rebuilds   {0};
    std::uint64_t corner_updates   {0};
    std::uint64_t tip_scans        {0};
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
    // a dimmed one.
    [[nodiscard]] auto pick_tip(const Frame_overlay_view& view, const Tip_pick& pick) -> std::optional<Frame_vector>;
    // Changes with everything a pick reads of the overlay and of the nodes it draws on.
    [[nodiscard]] auto get_pick_stamp() const -> std::uint64_t;
    // Its indices; the pointers are empty.
    [[nodiscard]] auto get_hover_element() const -> const Hovered_component& { return m_hover_element; }
    [[nodiscard]] auto is_hovered       (const erhe::scene::Mesh& mesh, std::size_t primitive_index) const -> bool;
    void set_held(const std::optional<Held_frame_vector>& held);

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

    // One or more vectors with one start and one frame.
    class Record
    {
    public:
        std::size_t  first       {0}; // in Vector_list::corners
        std::size_t  count       {0};
        std::size_t  first_shape {0}; // in Vector_list::shapes, `count` of them; none on the point
        unsigned int kinds       {0}; // bits, 1 << Frame_vector_kind
        Mark_place   place       {Mark_place::between_facets};
        bool         is_hovered  {false}; // a selected one under the pointer
        bool         is_covered  {false}; // another list draws the same vectors
        glm::vec3    point       {0.0f};  // the rest in mesh space
        glm::vec3    normal      {0.0f};
        glm::vec3    tangent     {0.0f};
        float        handedness  {1.0f};
    };

    class Vector_list
    {
    public:
        std::vector<Record>       records;
        std::vector<GEO::index_t> corners;
        std::vector<GEO::index_t> facets; // parallel to corners
        std::vector<Corner_shape> shapes;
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

        [[nodiscard]] auto is_same(const Target& other) const -> bool;
        [[nodiscard]] auto is_capped() const -> bool { return (selected.left_out + others.left_out) > 0; }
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

    [[nodiscard]] static auto get_thickness(float thickness, Pass pass) -> float;
    void update             ();
    void rebuild_lists      ();
    void rebuild_hover      ();
    void clear_lists        ();
    void append_tip_mark    (std::size_t color, const Frame_overlay_view& view, const glm::vec3& tip, float length);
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
    void append_record      (const Build& build, unsigned int kinds, Mark_place place, Vector_list& list); // of m_members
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

    App_context&                    m_context;
    const Mesh_component_selection& m_selection;
    Weld_state_cache&               m_weld_states;

    bool                                    m_lists_dirty{false};
    bool                                    m_hover_dirty{false};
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
    std::uint64_t                               m_revision      {0}; // counts every change of what is drawn
    std::optional<Held_frame_vector>            m_held;

    // Scratch, capacity kept
    Vertex_walk                                    m_walk;
    std::vector<GEO::index_t>                      m_members;
    std::vector<GEO::index_t>                      m_member_facets;
    std::vector<std::uint8_t>                      m_group_marks;
    std::array<std::vector<erhe::renderer::Line>, 4> m_lines; // by color
    std::array<std::vector<glm::vec3>, 4>            m_line_normals;
    std::array<std::vector<glm::vec3>, 4>            m_mark_positions;
    std::array<std::vector<std::uint32_t>, 4>        m_mark_indices;
};

} // namespace editor
