#pragma once

#include "transform/live_vertex_writer.hpp"
#include "transform/mesh_edit_target.hpp"

#include "erhe_geometry/corner_frame.hpp"

#include <geogram/basic/numeric.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <unordered_set>
#include <vector>

namespace erhe { class Item_base; class Item_host; }

enum class Mesh_transform_mode : unsigned int; // config/generated/mesh_transform_mode.hpp

namespace editor {

class App_context;
enum class Component_edit_block : unsigned int;
class Transform_tool_shared;

[[nodiscard]] auto is_frame_transform_mode(Mesh_transform_mode mode) -> bool;

// The transform mode of the active component mode: corner mode has its own setting (doc/editor/transform.md "Frame rotation").
[[nodiscard]] auto get_component_transform_mode(const App_context& context) -> Mesh_transform_mode;

// What a value edit gives every corner: the components a mask names, in the mesh's local space.
class Frame_values
{
public:
    glm::vec3     normal      {0.0f};
    glm::vec3     tangent     {0.0f};
    std::uint32_t normal_mask {0};    // bit per component
    std::uint32_t tangent_mask{0};
    float         handedness  {0.0f}; // 0: each corner keeps its own
};

// Why a value edit is not applied: what some corner would get is zero, not finite or (a tangent) along its normal.
enum class Frame_values_refusal : unsigned int
{
    none = 0,
    normal,
    tangent
};

// How an edit turns the corners it holds, from the start.
class Frame_turn
{
public:
    enum class Kind : unsigned int
    {
        world = 0, // all by one rotation in the world
        twist,     // the tangents, each about its own normal as shown
        values     // not a turn: the corners take typed values
    };
    Kind       kind    {Kind::world};
    glm::dquat rotation{1.0, 0.0, 0.0, 0.0}; // world
    double     angle   {0.0};                // twist, in radians
    Frame_values values{};                   // values
};

enum class Frame_edit_driver : unsigned int
{
    gizmo = 0, // or a turn typed in the Transform window
    vector,    // the drag of a drawn vector's tip
    values     // the Normal, Tangent and Handedness rows of the Properties window
};

// The corners a vector drag turns: without a mesh, those of the selection.
class Frame_edit_corners
{
public:
    std::shared_ptr<erhe::scene::Mesh> mesh;
    std::size_t                        primitive_index{0};
    std::span<const GEO::index_t>      corners; // ascending
};

// Turns the corner normals or tangent frames of the mesh component selection, or those of one drawn vector, or gives the
// selection's corners typed values (doc/editor/transform.md "Frame rotation").
class Mesh_frame_transform
{
public:
    // Idle frames: places the gizmo. False hides it: nothing selected can be edited.
    auto update_anchor(App_context& context, Transform_tool_shared& shared) -> bool;
    // The selection, the mode or a geometry changed: the next update_anchor() reads them again.
    void mark_anchor_stale();

    void begin (App_context& context);
    void begin (App_context& context, Mesh_transform_mode mode, const Frame_edit_corners& corners); // of a vector drag
    void apply (App_context& context, const Transform_tool_shared& shared, const glm::mat4& updated_world_from_anchor);
    void apply (App_context& context, const Frame_turn& turn);
    void begin_values(App_context& context); // of the selection
    [[nodiscard]] auto get_refusal() const -> Frame_values_refusal { return m_refusal; } // of the last apply()
    void commit(App_context& context);
    void cancel(App_context& context);

    [[nodiscard]] auto is_active           () const -> bool { return m_active; }
    [[nodiscard]] auto get_driver          () const -> Frame_edit_driver { return m_driver; }
    // Whether the selection still names the corners the edit began with; an edit of one vector does not depend on it.
    [[nodiscard]] auto is_selection_kept   (const App_context& context) -> bool;
    [[nodiscard]] auto references_item_host(const erhe::Item_host* item_host) const -> bool;
    [[nodiscard]] auto references_any      (const std::unordered_set<const erhe::Item_base*>& items) const -> bool;
    [[nodiscard]] auto references_geometry (const erhe::scene::Mesh& mesh, const erhe::geometry::Geometry& geometry) const -> bool; // either
    [[nodiscard]] auto is_geometry_replaced() const -> bool; // of some mesh the edit holds

private:
    // What a node turns into the gizmo's place and orientation, summed over one mesh primitive.
    class Anchor_part
    {
    public:
        std::weak_ptr<erhe::scene::Mesh>        mesh;
        std::size_t                             primitive_index{0};
        std::weak_ptr<erhe::geometry::Geometry> geometry;
        glm::dvec3                              position_sum{0.0};
        std::size_t                             position_count{0};
        glm::dvec3                              normal_sum{0.0};
        glm::dvec3                              tangent_sum{0.0};
        glm::vec3                               first_normal{0.0f, 1.0f, 0.0f}; // when the sum has no direction
        Component_edit_block                    block{};                        // when the part was read
        bool                                    is_editable{false};
    };

    class Group : public Mesh_edit_target
    {
    public:
        glm::dmat3                                               world_from_node{1.0};
        std::vector<GEO::index_t>                                corners;  // ascending
        std::vector<std::size_t>                                 elements; // parallel to corners, in the geometry edit
        std::optional<std::size_t>                               geometry_edit;
        std::shared_ptr<erhe::primitive::Primitive_render_shape> live_render_shape; // null: an earlier group writes it
        erhe::geometry::Normal_style                             normal_style_before{erhe::geometry::Normal_style::corner_normals};
        Live_vertex_writer                                       vertex_writer;
    };

    // A corner of a point whose corners can come apart or together during the edit.
    class Watched_corner
    {
    public:
        std::optional<std::size_t>   element;     // empty: not edited
        GEO::vec3f                   raw_normal;  // as shown at the start
        erhe::geometry::Corner_frame start;
    };

    class Watched_point
    {
    public:
        std::size_t first{0}; // in watched_corners
        std::size_t count{0};
    };

    enum class State : unsigned int { start = 0, edited };

    // The live state of one Geometry, for every group on it. Every step computes from the start frames.
    class Geometry_edit
    {
    public:
        std::shared_ptr<erhe::geometry::Geometry>  geometry;
        erhe::geometry::Normal_style               normal_style_before{erhe::geometry::Normal_style::corner_normals};
        State                                      state{State::start};
        std::size_t                                group_count{0};
        std::vector<GEO::index_t>                  corners; // of its groups, ascending, each once
        std::vector<erhe::geometry::Stored_frame>  stored;  // before the edit, parallel to corners
        std::vector<erhe::geometry::Corner_frame>  start;   // parallel to corners
        std::vector<erhe::geometry::Corner_frame>  current; // parallel to corners
        std::vector<std::uint8_t>                  is_turned; // parallel to corners: the others keep what they store
        std::vector<GEO::vec3f>                    shown;   // another style only: the normals before the edit, parallel to corners
        // Another style only: the other corners store the normal they show while the edit is live.
        std::vector<GEO::index_t>                  other_corners;
        std::vector<std::optional<GEO::vec3f>>     other_stored;
        std::vector<GEO::vec3f>                    other_shown;
        std::vector<Watched_point>                 watched_points;
        std::vector<Watched_corner>                watched_corners;
        std::vector<std::uint8_t>                  relations; // of the corner pairs of the watched points
    };

    void read_anchor_parts(App_context& context);
    [[nodiscard]] auto are_anchor_parts_live(const App_context& context) const -> bool;

    void add_group        (const std::shared_ptr<erhe::scene::Mesh>& mesh, std::size_t primitive_index, std::span<const GEO::index_t> corners);
    void add_selection    (const App_context& context);
    void begin_holds      ();
    void begin_live_writes(App_context& context);
    void capture_geometry (Geometry_edit& edit);
    void watch_points     (Geometry_edit& edit);
    // True when two corners of a watched point came apart or together since the last call.
    [[nodiscard]] static auto update_relations(Geometry_edit& edit) -> bool;

    [[nodiscard]] static auto has_turned(const Geometry_edit& edit) -> bool; // some corner of it

    // False when no corner of the edit turns.
    auto rotate_corners (const Frame_turn& turn) -> bool;
    // Writes the state into the Geometry objects, the vertices and the drawn vectors. A Geometry without a turned corner stays at the start.
    void write_state    (App_context& context, State state);
    static void write_geometry(Geometry_edit& edit, State state);
    // Gives the frame the typed values; on a refusal it is left part way.
    [[nodiscard]] static auto set_values(erhe::geometry::Corner_frame& frame, const Frame_values& values) -> Frame_values_refusal;
    void finish         ();

    std::vector<Anchor_part>   m_anchor_parts;
    bool                       m_anchor_stale{true};

    std::vector<Group>         m_groups;
    std::vector<Geometry_edit> m_geometry_edits; // empty until something turns
    Mesh_transform_mode        m_mode{};         // captured at begin()
    Frame_edit_driver          m_driver{Frame_edit_driver::gizmo};
    bool                       m_of_selection{true};
    bool                       m_active{false};
    Frame_values_refusal       m_refusal{Frame_values_refusal::none};
    const char*                m_values_description{""}; // of the last applied values
    std::vector<GEO::index_t>  m_corner_scratch;
};

} // namespace editor
