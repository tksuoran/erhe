#pragma once

#include "level/kit_frame.hpp"

#include "erhe_geometry/facet_tags.hpp"

#include <geogram/basic/numeric.h>

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace GEO { class Mesh; }
namespace erhe::geometry { class Geometry; }

namespace editor {

// The facet attribute of a generated mesh that names each facet's material slot, an index into
// Kit_shape_definition::material_slots (D1.11).
constexpr const char* c_kit_slot_attribute = "kit_slot";

// A level 1 wind branch (doc/plans/foliage_wind.md D5): node-space root and tip, phase in turns, flexibility factor.
class Kit_wind_branch
{
public:
    glm::vec3 root       {0.0f};
    glm::vec3 tip        {0.0f};
    float     phase      {0.0f}; // turns, [0, 1)
    float     flexibility{1.0f}; // factor on the shape's level 1 flexibility, [0, 1]
};

class Kit_mesh_builder;

// A shape's hard edge angle unless it sets its own: an octagon's turns shade round, a box's corners and a cap's rim stay sharp.
constexpr float c_kit_default_hard_edge_degrees = 50.0f;

// Metres of parametric coordinate per tile of texture coordinate 0 (doc/editor/level_kit_shapes.md "Texture coordinates").
constexpr float c_kit_metres_per_tile = 1.0f;

// The facet attribute of a generated mesh that holds each facet's Kit_texture_kind.
constexpr const char* c_kit_texture_kind_attribute = "kit_texture_kind";

// The facet attribute of a generated mesh that holds each facet's stated periods of s and t in tiles (its
// Kit_texture_scope's), 0 for none.
constexpr const char* c_kit_texture_period_attribute = "kit_texture_period";

// What the parametric coordinates of a facet measure: metric ones are metres of surface distance, written as tiles of
// c_kit_metres_per_tile; planar ones are metric and a projection in the facet's plane (no stretch); fitted ones span
// one image across a part (a leaf, a blade) and are written as they are.
enum class Kit_texture_kind : unsigned int {
    metric = 0,
    fitted,
    planar
};

// The frame of Kit_mesh_builder::map_planar() and map_projected(), in piece coordinates; the axes need not be unit length.
class Kit_texture_frame
{
public:
    glm::vec3 origin {0.0f};
    glm::vec3 x_axis {1.0f, 0.0f, 0.0f};
    glm::vec3 up_axis{0.0f, 1.0f, 0.0f};
};

// The frame of Kit_mesh_builder::map_fitted(): a leaf's axis from its tip to its attachment and its half width across,
// across at right angles to the axis; the upper face is the one whose normal is along cross(attachment - tip, across).
class Kit_leaf_frame
{
public:
    glm::vec3 attachment{0.0f};
    glm::vec3 tip       {0.0f};
    glm::vec3 across    {0.0f}; // the half width
};

enum class Kit_axis : unsigned int { x = 0, y, z };
[[nodiscard]] auto c_str(Kit_axis axis) -> const char*;

// How Kit_mesh_builder::add_box() maps its faces.
enum class Kit_box_map_mode : unsigned int {
    upright = 0, // every face as flat faces from the texture frame
    along,       // the four faces along the axis s along it, t across; the two end faces upright
    longest,     // along the longest side where it is longest_ratio times the next, else upright
    fitted       // one image per face, 0 to 1, Kit_texture_kind::fitted
};
[[nodiscard]] auto c_str(Kit_box_map_mode mode) -> const char*;

class Kit_box_map
{
public:
    Kit_box_map_mode                 mode         {Kit_box_map_mode::upright};
    Kit_axis                         axis         {Kit_axis::x}; // along: an axis of the box's frame
    float                            longest_ratio{4.0f};
    std::optional<Kit_texture_frame> texture_frame{};            // empty: the box's frame (origin, x, y)
    glm::vec2                        offset       {0.0f};        // added after the turns; metres, or images when fitted
    int                              quarter_turns{0};           // counter-clockwise turns of the map
};

// The map of a long member along an axis of its box's frame.
[[nodiscard]] inline auto make_kit_box_map_along(const Kit_axis axis) -> Kit_box_map
{
    return Kit_box_map{.mode = Kit_box_map_mode::along, .axis = axis};
}

// How Kit_mesh_builder::add_strip() runs its strip.
enum class Kit_strip_path : unsigned int {
    open = 0,
    closed    // a cell from the last vertices back to the first
};

enum class Kit_strip_map : unsigned int {
    from_vertices = 0, // the parameters the vertices carry
    ruled,             // s the arc length along the first row, its seam at index 0; t the length of each ruling to
                       // the second row, 0 on the second row; a fan's point takes its cell's middle s
    none               // no coordinates: the caller maps the facets (a flat face on vertices of a surface, map_planar())
};

// Saves the builder's texture state (the periods and the texture kind) and restores it when it ends; scopes nest.
// The periods are set only here and stated per facet (c_kit_texture_period_attribute); 0 for none. Each facet's s is
// unwrapped against its first corner by the s period, so a ring closing with (i + 1) % n needs no seam vertex.
class Kit_texture_scope
{
public:
    explicit Kit_texture_scope(Kit_mesh_builder& builder);
    Kit_texture_scope(Kit_mesh_builder& builder, float s_period, Kit_texture_kind kind, float t_period = 0.0f);
    ~Kit_texture_scope() noexcept;
    Kit_texture_scope(const Kit_texture_scope&)            = delete;
    Kit_texture_scope& operator=(const Kit_texture_scope&) = delete;

private:
    Kit_mesh_builder& m_builder;
    float             m_s_period;
    float             m_t_period;
    Kit_texture_kind  m_kind;
};

// How a generator helper's vertices take w1 inside a branch scope (doc/editor/level_tools.md "Wind data").
enum class Kit_branch_w1 : unsigned int {
    from_scope = 0, // the scope's current w1: a part attached to the branch at one point, or a part outside any branch
    by_arc_length   // each station its arc length share along the part's centreline: the part is the branch
};

// Arc length shares along a curve: the cumulative chord lengths of c_samples + 1 evenly spaced parameters, interpolated.
class Kit_arc_length
{
public:
    static constexpr int c_samples = 64;

    // center(t) for t in [0, 1]; a zero-length curve gives the parameter itself.
    template <typename Center>
    explicit Kit_arc_length(const Center& center)
    {
        glm::vec3 previous = center(0.0f);
        m_cumulative[0] = 0.0f;
        for (int i = 1; i <= c_samples; ++i) {
            const glm::vec3 point = center(static_cast<float>(i) / static_cast<float>(c_samples));
            m_cumulative[static_cast<std::size_t>(i)] = m_cumulative[static_cast<std::size_t>(i - 1)] + glm::length(point - previous);
            previous = point;
        }
    }

    // The share of the arc length from t = 0 to t, clamped to [0, 1]; 1 at t = 1.
    [[nodiscard]] auto get_share(float t) const -> float;
    // The length of the curve, from its samples.
    [[nodiscard]] auto get_length() const -> float { return m_cumulative[c_samples]; }

private:
    std::array<float, c_samples + 1> m_cumulative{};
};

// Calls add_first(i, j) for each triangle of the points i and i + 1 of the first row and j of the second, and
// add_second(i, j) for each of i, j + 1 and j, from the start of both rows to their ends by rising keys.
template <typename Add_first, typename Add_second>
void visit_kit_band(const std::span<const float> first_keys, const std::span<const float> second_keys, Add_first&& add_first, Add_second&& add_second)
{
    std::size_t i = 0;
    std::size_t j = 0;
    while (((i + 1) < first_keys.size()) || ((j + 1) < second_keys.size())) {
        const bool advance_first = ((j + 1) >= second_keys.size()) || (((i + 1) < first_keys.size()) && (first_keys[i + 1] <= second_keys[j + 1]));
        if (advance_first) {
            add_first(i, j);
            ++i;
        } else {
            add_second(i, j);
            ++j;
        }
    }
}

// What Kit_mesh_builder::add_hard_creases() makes of an edge that one facet alone uses.
enum class Kit_crease_rim : unsigned int {
    open = 0, // nothing
    hard      // a hard edge: another part's facet joins it there
};

// The vertices a builder adds while this scope lives belong to the branch (doc/editor/level_tools.md "Wind data");
// before and after it they are level 0 only. Scopes do not nest.
class Kit_wind_branch_scope
{
public:
    Kit_wind_branch_scope(Kit_mesh_builder& builder, const Kit_wind_branch& branch);
    ~Kit_wind_branch_scope() noexcept;
    Kit_wind_branch_scope(const Kit_wind_branch_scope&)            = delete;
    Kit_wind_branch_scope& operator=(const Kit_wind_branch_scope&) = delete;

    // w1 of the vertices added after this call. Without it w1 is the projection on root - tip clamped to [0, 1],
    // which is right for a straight branch only: ring solids and curved blades state w1.
    void set_w1  (float w1);

private:
    Kit_mesh_builder& m_builder;
};

// What Kit_mesh_copy takes from a mesh besides its polygons and texture coordinates.
enum class Kit_mesh_slots : unsigned int {
    of_part = 0, // the slot of the part
    of_facets    // each facet's c_kit_slot_attribute; the part's where the mesh has none
};
[[nodiscard]] auto c_str(Kit_mesh_slots slots) -> const char*;

enum class Kit_mesh_edges : unsigned int {
    by_angle = 0, // an edge is hard beyond the shape's hard edge angle
    hard,         // every edge between faces of two planes
    as_given      // the mesh's normals
};
[[nodiscard]] auto c_str(Kit_mesh_edges edges) -> const char*;

// The wind attributes of a vertex (doc/erhe/geometry.md "Wind attributes").
class Kit_wind_vertex
{
public:
    glm::vec4 branch_origin{0.0f}; // xyz root, w w1
    glm::vec4 branch_axis  {0.0f}; // xyz tip - root, w phase
    glm::vec4 leaf         {0.0f}; // leaf x, reserved, flexibility factor, 0
};

// The polygons of a mesh in arrays of its own: reading a GEO::Mesh binds its attributes, which one thread at a time may
// do, where several read a copy. Vertices that no facet uses are left out.
class Kit_mesh_copy
{
public:
    Kit_mesh_copy(const GEO::Mesh& mesh, Kit_mesh_slots slots, Kit_mesh_edges edges);

    [[nodiscard]] auto get_facet_count () const -> std::size_t { return first_corners.size() - 1; }
    [[nodiscard]] auto get_highest_slot() const -> uint32_t; // of facet_slots; 0 when they are empty
    [[nodiscard]] auto has_wind_branch () const -> bool;     // of any vertex; one with a leaf coordinate alone has none
    // The tags of the geometry that the mesh is of.
    void take_facet_tags(const erhe::geometry::Geometry& geometry);

    std::vector<glm::vec3>                positions;
    std::vector<uint32_t>                 first_corners;    // per facet, and the end
    std::vector<uint32_t>                 corner_vertices;
    std::vector<std::optional<glm::vec2>> corner_texcoords; // set 0
    std::vector<std::optional<glm::vec3>> corner_normals;   // empty: edges is not as_given
    std::vector<uint32_t>                 facet_slots;      // empty: the part's
    std::vector<Kit_texture_kind>         facet_texture_kinds;
    std::vector<glm::vec2>                facet_periods;    // tiles
    std::vector<Kit_wind_vertex>          wind_vertices;    // empty: the mesh has no wind attributes
    std::vector<uint64_t>                 facet_tags;       // bits of facet_tag_names; empty: the mesh carries none
    erhe::geometry::Facet_tag_names       facet_tag_names;
    Kit_mesh_edges                        edges{Kit_mesh_edges::by_angle};
};

// Collects positions and convex counter-clockwise facets, then writes them into a GEO::Mesh.
class Kit_mesh_builder
{
public:
    // crease_degrees: the shape's crease angle (get_kit_crease_degrees()), which the blocks' hard edges by angle follow.
    explicit Kit_mesh_builder(float crease_degrees = c_kit_default_hard_edge_degrees);

    [[nodiscard]] auto get_crease_degrees() const -> float;

    // The per-vertex values of an added branch vertex, for the vertices a solid adds (the stations of a ring solid).
    void set_vertex_wind  (uint32_t vertex, float w1, float leaf_x);
    // The leaf coordinate of an added vertex, inside or outside a branch scope: 0 on wood and where a leaf is
    // attached, 1 at a leaf's tip (doc/editor/level_tools.md "Wind data").
    void set_vertex_leaf_x(uint32_t vertex, float leaf_x);
    // The leaf coordinate of the vertices from first to the last added: 0 out to inner beyond the one nearest to
    // attachment, rising with the distance from attachment to tip_x at the farthest.
    void set_leaf_x_by_distance(uint32_t first, const glm::vec3& attachment, float inner, float tip_x);
    // The same by the height over attachment along up, a unit vector: 0 up to inner over it, tip_x at the highest.
    void set_leaf_x_by_height(uint32_t first, const glm::vec3& attachment, const glm::vec3& up, float inner, float tip_x);
    // Puts an added vertex on a branch of its own, outside any scope (the radial branches of one ring solid); its leaf
    // coordinate stays.
    void set_vertex_wind_branch(uint32_t vertex, const Kit_wind_branch& branch, float w1);
    // Whether a branch scope is open.
    [[nodiscard]] auto is_in_wind_branch() const -> bool;
    // The w1 of an added vertex of the open branch scope.
    void set_vertex_w1    (uint32_t vertex, float w1);
    // The w1 of the vertices of the open branch scope from first to the last added: 1 past the middle of the branch, else 0.
    void set_w1_by_end    (uint32_t first);
    // Inside a branch scope: as Kit_wind_branch_scope::set_w1(), for a helper given the builder alone.
    void set_wind_w1      (float w1);

    // The material slot of the facets added after this call; 0 until set.
    void set_slot    (uint32_t slot);
    [[nodiscard]] auto get_slot() const -> uint32_t;

    // Parametric coordinates (s, t): metres of surface distance along the two directions of the geometry that adds
    // them. A facet added when every vertex has them takes them on its corners; a facet without them writes no texture
    // coordinate 0 (doc/editor/level_kit_shapes.md "Texture coordinates").
    void set_vertex_param   (uint32_t vertex, const glm::vec2& param);
    // Replaces the corner coordinates of the facet added last, one per corner: a vertex with two values (a hard edge).
    void set_facet_params   (std::span<const glm::vec2> params);
    // Maps the facets from first_facet on in their own planes from the frame, marked planar; never applied unless
    // called (doc/editor/level_kit_shapes.md "Builder").
    void map_planar         (uint32_t first_facet, const Kit_texture_frame& frame);
    // As map_planar(), one direction for the facets that lie in one plane and join: the triangles of a face read as one.
    void map_faces          (uint32_t first_facet, const Kit_texture_frame& frame);
    // Projects each facet along the one of the frame's six directions it faces most, marked metric: up to sqrt(3)
    // stretch, and a seam where the direction changes. Between two directions the frame's x wins, then its up.
    void map_projected_sides(uint32_t first_facet, const Kit_texture_frame& frame);
    // As map_planar(), each facet moved along v to continue the facet before it across their shared edge along u (one u
    // direction): a strip bent about level lines reads unrolled.
    void map_unrolled       (uint32_t first_facet, const Kit_texture_frame& frame);
    // Maps each facet in its own plane, u along its first edge from its first corner and v 0 at its last one, marked metric:
    // a quad reads as a cell of a ruled strip (add_strip()).
    void map_first_edge     (uint32_t first_facet);
    // Maps the facets from first_facet on by one projection along the frame's x and up axes, marked metric;
    // every facet must face cross(x_axis, up_axis) (verified). See doc/editor/level_kit_shapes.md "Builder".
    void map_projected      (uint32_t first_facet, const Kit_texture_frame& frame);
    // Maps the facets from first_facet on fitted to the leaf frame, marked fitted; wall_facets (ascending) map flat
    // about wall_origin. See doc/editor/level_kit_shapes.md "Builder".
    void map_fitted         (uint32_t first_facet, const Kit_leaf_frame& frame, std::span<const uint32_t> wall_facets = {}, const std::optional<glm::vec3>& wall_origin = {});
    // The kind of the facets added after this call; metric until set.
    void set_texture_kind   (Kit_texture_kind kind);
    [[nodiscard]] auto get_texture_kind() const -> Kit_texture_kind;
    [[nodiscard]] auto get_facet_count() const -> uint32_t;

    // Tags added facets, first to end - 1 (doc/erhe/geometry.md "Facet tags"). They do not change the mesh.
    void add_facet_tag   (uint32_t first_facet, uint32_t end_facet, std::string_view name);
    // Gives the facets that write() made, from first_facet on, their tags; nothing when none has one.
    void write_facet_tags(erhe::geometry::Geometry& geometry, uint32_t first_facet) const;

    auto add_vertex  (const glm::vec3& position) -> uint32_t;
    auto add_vertex  (const glm::vec3& position, const glm::vec2& param) -> uint32_t;
    void add_triangle(uint32_t a, uint32_t b, uint32_t c);
    void add_quad    (uint32_t a, uint32_t b, uint32_t c, uint32_t d);
    // With the corner coordinates as they are: those of the vertices are not read, so a facet may go any way around.
    void add_facet   (std::span<const uint32_t> corners, std::span<const glm::vec2> params);
    void add_polygon (std::span<const uint32_t> corners);

    // The box [lo, hi] of the piece's frame, mapped upright.
    void add_box     (const glm::vec3& min_corner, const glm::vec3& max_corner);
    // The box [lo, hi] of the frame: 8 vertices, 6 quads in the order of add_box(lo, hi), mapped by the map.
    void add_box     (const Kit_frame& frame, const glm::vec3& lo, const glm::vec3& hi, const Kit_box_map& map = {});
    // The facets of a generated mesh (a sweep) under the current slot; a quad becomes two triangles, since a bent sweep's quads are not planar.
    // A facet whose corners all carry texture coordinate 0 takes them as its corner coordinates.
    void add_mesh    (const GEO::Mesh& mesh);
    // The polygons as they are, placed by the frame, with their slots, texture coordinates, normals, hard edges and wind
    // attributes; in a branch scope, which a mesh with branches cannot be in, their leaf coordinates alone.
    void add_mesh    (const Kit_mesh_copy& mesh, const Kit_frame& frame);
    // A box from a to b (P4), a != b: width along the horizontal normal of the axis, height along the normal above it;
    // mapped along a - b.
    void add_beam    (const glm::vec3& a, const glm::vec3& b, float width, float height);
    // Facets between two rows of added vertices of equal count, (first[i], first[i + 1], second[i + 1], second[i]); a
    // cell whose two vertices of one row are one vertex is a triangle, so a row repeating one vertex makes a fan.
    void add_strip   (std::span<const uint32_t> first, std::span<const uint32_t> second, Kit_strip_path path = Kit_strip_path::open, Kit_strip_map map = Kit_strip_map::from_vertices);
    // Triangles between two polylines whose keys rise along each, advancing on the smaller next key; they wind
    // (first[i], first[i + 1], second[j]). A closed ring repeats its first vertex at the end with its key plus a turn.
    void add_band    (std::span<const uint32_t> first, std::span<const float> first_keys, std::span<const uint32_t> second, std::span<const float> second_keys, Kit_strip_map map = Kit_strip_map::from_vertices);

    // A designed sharp edge between two vertices of a facet edge: the normals of the vertices on it do not average across it.
    void add_hard_edge(uint32_t a, uint32_t b);
    // The hard edges around a ring of count vertices from first: first + i to first + (i + 1) % count.
    void add_hard_loop(uint32_t first, uint32_t count);
    // Whether an edge of the row of count vertices from first (closed: back to first) joins two facets from first_facet
    // on within the crease angle, so that it shades smooth unless named hard.
    [[nodiscard]] auto has_smooth_edge(uint32_t first, uint32_t count, Kit_strip_path path, uint32_t first_facet) const -> bool;
    // Names the edges of the facets from first_facet on sharper than crease_degrees that reach a hard edge's vertex
    // through such edges: write() averages at a hard edge's vertex whatever the angles.
    void add_hard_edges_by_angle(uint32_t first_facet, float crease_degrees);
    // Names hard every edge between two facets from first_facet on that do not lie in one plane: a solid of flat faces,
    // each mapped in its own plane, whose creases are crisp at any angle.
    void add_hard_creases(uint32_t first_facet, Kit_crease_rim rim = Kit_crease_rim::open);
    // Makes one vertex, the first, of those from first_vertex on that lie within c_kit_near_miss_distance of each other,
    // whose facets are those from first_facet on (doc/editor/level_kit_shapes.md "Builder").
    void weld_from(uint32_t first_vertex, uint32_t first_facet);
    // The vertices from first to the last added shade round whatever the angles between their facets: write() gives
    // their corners normals as at a hard edge's vertex, split by the hard edges alone (a lumpy foliage clump).
    void set_smooth_from(uint32_t first);

    // Moves the vertices from first to the last added from the frame's coordinates to the piece's, for a part made in its own
    // coordinates whose facets map fitted. by_arc_length: they have stated w1, else they take the open scope's.
    void place_from(uint32_t first, const Kit_frame& frame, Kit_branch_w1 w1);

    // Writes the facets with their slots, texture kinds and periods, texture coordinate 0, the corner normals at
    // hard edges and smooth vertices, and the wind attributes when a vertex has a wind branch.
    void write       (GEO::Mesh& mesh) const;

    [[nodiscard]] auto get_positions() const -> const std::vector<glm::vec3>&;

private:
    friend class Kit_texture_scope;
    void finish_facet();
    auto begin_corner_params() -> std::size_t; // of the facet added last
    void split_at_doubled_corner(std::size_t facet); // the facets it makes are the last
    // Index into m_corner_params of the facet's first corner; the end of m_corner_params for facet == facet count.
    [[nodiscard]] auto get_corner_offset(uint32_t facet) const -> std::size_t;
    // The facet's coordinates on the plane of the normal, as map_planar() directs them.
    void map_facet(uint32_t facet, const glm::vec3& normal, const Kit_texture_frame& frame, Kit_texture_kind kind);
    // The 8 corners in add_box() order; signed_extent is the length of each side along the frame's axes, below 0 from high to low.
    void add_box_corners(const std::array<glm::vec3, 8>& corners, const Kit_frame& frame, const glm::vec3& signed_extent, const Kit_box_map& map);

    std::vector<glm::vec3>                m_positions;
    std::vector<std::vector<uint32_t>>    m_facets;
    std::vector<uint32_t>                 m_facet_slots;
    std::vector<Kit_texture_kind>         m_facet_texture_kinds;
    std::vector<glm::vec2>                m_facet_periods; // s and t, metres, 0 for none
    std::vector<uint64_t>                 m_facet_tags;    // bits of m_facet_tag_names; may end before the last facet
    erhe::geometry::Facet_tag_names       m_facet_tag_names;
    std::vector<std::optional<glm::vec2>> m_corner_params; // the corners of every facet in order
    std::vector<std::optional<glm::vec3>> m_corner_normals; // as given with a mesh, by corner; may end before the last one
    std::vector<std::size_t>              m_facet_corner_offsets; // per facet, its first corner in m_corner_params
    std::vector<std::optional<glm::vec2>> m_vertex_params; // parallel to m_positions once set
    float                                 m_s_period{0.0f};
    float                                 m_t_period{0.0f}; // stated only, t is not unwrapped
    Kit_texture_kind                      m_texture_kind{Kit_texture_kind::metric};
    bool                                  m_vertex_params_read{true}; // false inside add_strip() and add_band() with Kit_strip_map::none
    std::vector<uint64_t>              m_hard_edges; // (min vertex << 32) | max vertex
    std::vector<std::array<uint32_t, 2>> m_smooth_ranges; // [first, end) vertex ranges of set_smooth_from()
    uint32_t                           m_slot{0};
    float                              m_crease_degrees{c_kit_default_hard_edge_degrees};

    [[nodiscard]] auto make_wind_vertex(const glm::vec3& position) const -> Kit_wind_vertex;
    friend class Kit_wind_branch_scope;

    std::vector<Kit_wind_vertex>       m_wind_vertices; // parallel to m_positions once a branch was set
    std::optional<Kit_wind_branch>     m_wind_branch;
    std::optional<float>               m_wind_w1;
};

// The angle of a polygon at its corner, radians; 0 for a corner with a zero-length side.
[[nodiscard]] auto get_kit_corner_angle(const glm::vec3& previous, const glm::vec3& corner, const glm::vec3& next) -> float;

// Writes c_kit_slot_attribute of these facets; the others keep theirs, or have 0 where the mesh had none.
void set_kit_facet_slots(GEO::Mesh& mesh, std::span<const GEO::index_t> facets, uint32_t slot);

// The slot of every facet of a generated mesh; 0 for every facet of a mesh without c_kit_slot_attribute.
void read_kit_facet_slots(const GEO::Mesh& mesh, std::vector<uint32_t>& out_slots);

// The texture kind of every facet of a generated mesh; metric for every facet of a mesh without c_kit_texture_kind_attribute.
void read_kit_facet_texture_kinds(const GEO::Mesh& mesh, std::vector<Kit_texture_kind>& out_kinds);

// The stated periods of s and t of every facet of a generated mesh in tiles; 0 for a mesh without c_kit_texture_period_attribute.
void read_kit_facet_texture_periods(const GEO::Mesh& mesh, std::vector<glm::vec2>& out_periods);

// Give the facets of `mesh` the slots, or the texture kinds and periods, of those of `source`, which has as many.
void copy_kit_facet_slots        (const GEO::Mesh& source, GEO::Mesh& mesh); // nothing when `source` has none
void copy_kit_facet_texture_kinds(const GEO::Mesh& source, GEO::Mesh& mesh);

// The slot, texture kind and period of each facet of `mesh` from the facet of `source` it was made from.
void copy_kit_facet_attributes(const GEO::Mesh& source, GEO::Mesh& mesh, std::span<const GEO::index_t> source_facets);

// The facets of one slot with the vertices they use, their corner normals, texture coordinate 0 and wind attributes,
// into an empty mesh.
void extract_kit_slot_mesh(const GEO::Mesh& source, std::span<const uint32_t> facet_slots, uint32_t slot, GEO::Mesh& out_mesh);

} // namespace editor
