#pragma once

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/normal_style.hpp"

#include <glm/gtc/quaternion.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// The rules are stated in doc/erhe/geometry.md "Corner frames".

namespace erhe::geometry {

// A tangent whose sine to the unit normal is below this is near parallel: no frame is made from the pair.
inline constexpr float c_min_tangent_sine = 1.0e-2f;

// The vectors a primitive build uses for a corner, as stored: neither unit length nor square is guaranteed.
class Raw_corner_frame
{
public:
    GEO::vec3f normal   {0.0f, 1.0f, 0.0f};
    GEO::vec4f tangent  {0.0f, 0.0f, 0.0f, 1.0f};
    GEO::vec3f bitangent{0.0f, 0.0f, 0.0f};
};

// An orthonormal tangent frame.
class Corner_frame
{
public:
    [[nodiscard]] auto get_bitangent() const -> GEO::vec3f;

    GEO::vec3f normal    {0.0f, 1.0f, 0.0f};
    GEO::vec3f tangent   {1.0f, 0.0f, 0.0f};
    float      handedness{1.0f}; // +1 or -1
};

// Corner sets: clear and fill out_corners, each corner once. Vertex and edge sets need process_flag_build_edges.
void get_corners_of_vertex(const Geometry& geometry, GEO::index_t vertex, std::vector<GEO::index_t>& out_corners);
void get_corners_of_facet (const Geometry& geometry, GEO::index_t facet,  std::vector<GEO::index_t>& out_corners);
void get_corners_of_edge  (const Geometry& geometry, GEO::index_t edge,   std::vector<GEO::index_t>& out_corners);

[[nodiscard]] auto resolve_raw_corner_frame(
    const GEO::Mesh&       mesh,
    const Mesh_attributes& attributes,
    GEO::index_t           facet,
    GEO::index_t           corner,
    Normal_style           normal_style
) -> Raw_corner_frame;

[[nodiscard]] auto orthonormalize          (const Raw_corner_frame& raw) -> Corner_frame;
[[nodiscard]] auto resolve_corner_frame    (const Geometry& geometry, GEO::index_t corner, Normal_style normal_style) -> Corner_frame;
auto               materialize_corner_frame(Geometry& geometry, GEO::index_t corner, Normal_style normal_style) -> Corner_frame;
void               write_corner_frame      (Mesh_attributes& attributes, GEO::index_t corner, const Corner_frame& frame);

// Gives a corner a normal; a tangent and a bitangent it stores are made square to it.
void replace_corner_normal(const GEO::Mesh& mesh, Mesh_attributes& attributes, GEO::index_t facet, GEO::index_t corner, const GEO::vec3f& normal);

// Every corner stores the normal, and the tangent and bitangent if any, that it shows under the style: the geometry then
// looks the same under Normal_style::corner_normals.
void store_shown_frames(Geometry& geometry, Normal_style normal_style);

[[nodiscard]] auto get_shortest_arc(const GEO::vec3f& from, const GEO::vec3f& to) -> glm::dquat;

// A zero normal leaves the frame as it is.
[[nodiscard]] auto set_normal     (const Corner_frame& frame, const GEO::vec3f& normal) -> Corner_frame;
[[nodiscard]] auto rotate_frame   (const Corner_frame& frame, const glm::dquat& rotation) -> Corner_frame;
[[nodiscard]] auto flip_handedness(const Corner_frame& frame) -> Corner_frame;

// Welded corners of a point share their normal: the same direction within 0.1 degrees.
[[nodiscard]] auto are_normals_welded(const GEO::vec3f& lhs, const GEO::vec3f& rhs) -> bool;

// The corner normals a mesh shows under one Normal_style, by corner.
void get_shown_normals(const Geometry& geometry, Normal_style normal_style, std::vector<GEO::vec3f>& out_normals);

// An edge with two sides whose corners are not welded at one of its ends. Needs process_flag_build_edges.
[[nodiscard]] auto is_hard_edge(const Geometry& geometry, GEO::index_t edge, std::span<const GEO::vec3f> shown_normals) -> bool;

// The welded corners of every point, and the hard edges.
class Weld_state
{
public:
    class Group
    {
    public:
        GEO::index_t vertex             {GEO::NO_INDEX};
        std::size_t  first              {0}; // in corners
        std::size_t  count              {0};
        std::size_t  vertex_corner_count{0};
    };

    std::vector<Group>        groups;        // ascending vertices
    std::vector<GEO::index_t> corners;       // of the groups, ascending in each
    std::vector<GEO::index_t> corner_facets; // parallel to corners
    std::vector<std::size_t>  corner_groups; // by mesh corner, in groups
    std::vector<GEO::index_t> hard_edges;    // ascending
};

// Without connectivity every corner is a group of its own.
void compute_weld_state(const Geometry& geometry, Normal_style normal_style, Weld_state& out_state);

enum class Weld_action : unsigned int
{
    weld   = 0,
    unweld = 1
};

enum class Weld_elements : unsigned int
{
    vertices = 0,
    corners  = 1,
    edges    = 2,
    facets   = 3
};

class Corner_normal
{
public:
    GEO::index_t corner{GEO::NO_INDEX};
    GEO::vec3f   normal;
};

// The new normals of the corners a weld or unweld of the elements changes, ascending; it changes nothing itself.
// Needs process_flag_build_edges.
void compute_weld_normals(
    const Geometry&               geometry,
    Normal_style                  normal_style,
    Weld_action                   action,
    Weld_elements                 kind,
    std::span<const GEO::index_t> elements,
    std::vector<Corner_normal>&   out_normals
);

// Which corners of a point get one normal in a reset.
enum class Normal_reset : unsigned int
{
    smooth   = 0, // the smooth normal of the point
    flat     = 1, // each corner its facet's normal
    by_angle = 2  // facets that meet at less than the angle across edges at the point share one
};

// The new normals of the corners (of Weld_elements::corners kind) a reset changes, ascending. The angle is in radians
// and is read by by_angle only, which looks at all facets of each point.
void compute_reset_normals(
    const Geometry&               geometry,
    Normal_style                  normal_style,
    Normal_reset                  reset,
    float                         angle,
    std::span<const GEO::index_t> corners,
    std::vector<Corner_normal>&   out_normals
);

// The unit normal of the facets of the corners, each facet once, weighted by area; empty when they name no direction.
[[nodiscard]] auto get_area_weighted_normal(const Geometry& geometry, std::span<const GEO::index_t> corners) -> std::optional<GEO::vec3f>;

// The corners that do not show the normal yet, each with it, ascending.
void compute_set_normals(
    const Geometry&               geometry,
    Normal_style                  normal_style,
    std::span<const GEO::index_t> corners,
    const GEO::vec3f&             normal,
    std::vector<Corner_normal>&   out_normals
);

// Same handedness, and normals and tangents that differ by rounding only.
[[nodiscard]] auto is_same_frame(const Corner_frame& lhs, const Corner_frame& rhs) -> bool;

class Corner_frame_value
{
public:
    GEO::index_t corner{GEO::NO_INDEX};
    Corner_frame frame;
};

// The frames compute_mesh_tangents() gives the corners from texture coordinate set 0 and the shown normals; those
// that change go to out_frames, ascending. Returns how many of the corners have tangents from texture coordinates.
[[nodiscard]] auto compute_regenerated_tangents(
    const Geometry&                  geometry,
    Normal_style                     normal_style,
    std::span<const GEO::index_t>    corners,
    std::vector<Corner_frame_value>& out_frames
) -> std::size_t;

// The stored attributes of one element; an attribute the element does not carry is empty.
class Stored_frame
{
public:
    std::optional<GEO::vec3f> normal;
    std::optional<GEO::vec4f> tangent;
    std::optional<GEO::vec3f> bitangent;
};

enum class Frame_carry_state : unsigned int
{
    before = 0,
    after  = 1
};

// The stored values a vertex move changes, as they were before it: what an undo writes back.
class Stored_frame_values
{
public:
    void restore(Mesh_attributes& attributes) const;
    void clear  (); // frees

    [[nodiscard]] auto get_byte_count() const -> std::size_t;

private:
    friend class Frame_carry;

    template <typename T>
    class Values
    {
    public:
        std::vector<GEO::index_t> elements;
        std::vector<T>            values; // parallel to elements
    };

    template <typename Self, typename F>
    static void for_each(Self& self, F&& f); // f(values, member of Mesh_attributes)

    Values<GEO::vec3f>        m_corner_normal;
    Values<GEO::vec4f>        m_corner_tangent;
    Values<GEO::vec3f>        m_corner_bitangent;
    Values<GEO::vec3f>        m_facet_centroid;
    Values<GEO::vec3f>        m_facet_normal;
    Values<GEO::vec4f>        m_facet_tangent;
    Values<GEO::vec3f>        m_facet_bitangent;
    Values<GEO::vec3f>        m_vertex_normal;
    Values<GEO::vec4f>        m_vertex_tangent;
    Values<GEO::vec3f>        m_vertex_bitangent;
    Values<GEO::vec3f>        m_vertex_normal_smooth;
    std::vector<GEO::index_t> m_absent_vertex_normal_smooth;
};

// Carries stored frames through a vertex move. Keep one object: its buffers keep their capacity and update() allocates nothing.
class Frame_carry
{
public:
    class Element
    {
    public:
        GEO::index_t index  {GEO::NO_INDEX}; // corner, vertex or facet
        std::size_t  support{0};
        Stored_frame before;
        Stored_frame after;
    };

    class Vertex_element : public Element
    {
    public:
        std::optional<GEO::vec3f> smooth_before; // vertex_normal_smooth
        std::optional<GEO::vec3f> smooth_after;
    };

    class Facet_element : public Element
    {
    public:
        std::optional<GEO::vec3f> centroid_before; // facet_centroid
        std::optional<GEO::vec3f> centroid_after;
        GEO::vec3f                center_before;   // of the vertices
    };

    // Reads the state before the move, so call it before the positions change. Needs process_flag_build_edges.
    void capture(const Geometry& geometry, std::span<const GEO::index_t> moved_vertices);

    // Computes the after state from the captured one and the current positions; does not touch the attributes.
    void update(const GEO::Mesh& mesh);

    void write(Mesh_attributes& attributes, Frame_carry_state state) const;
    void clear();

    // The before values that differ from the after ones.
    void get_changed_before_values(Stored_frame_values& out_values) const;

    [[nodiscard]] auto get_corners () const -> std::span<const Element>;        // of the affected vertices
    [[nodiscard]] auto get_vertices() const -> std::span<const Vertex_element>; // of the moved facets
    [[nodiscard]] auto get_facets  () const -> std::span<const Facet_element>;  // with a moved vertex

private:
    // A facet around an affected vertex.
    class Context_facet
    {
    public:
        GEO::index_t                facet{GEO::NO_INDEX};
        std::optional<std::size_t>  moved_element; // in m_facets
        GEO::vec3f                  before;        // unit, zero for a degenerate facet
        GEO::vec3f                  after;
        std::size_t                 first_edge{0}; // in m_facet_edges
        std::size_t                 edge_count{0};
        glm::dmat3                  edge_products{0.0};     // sum of (edge before) * transpose(edge after)
        double                      edge_length_product{0.0}; // sum of the products of their lengths
    };

    class Facet_edge
    {
    public:
        GEO::index_t from{GEO::NO_INDEX};
        GEO::index_t to  {GEO::NO_INDEX};
        glm::dvec3   before{0.0};
    };

    // The facets whose summed normals turn a set of frames.
    class Support
    {
    public:
        std::size_t first{0}; // in m_support_facets
        std::size_t count{0};
        GEO::vec3f  reference;  // arc start when the sum before has no direction
        GEO::vec3f  before_sum;
        GEO::vec3f  after_sum;
        glm::dquat  rotation{1.0, 0.0, 0.0, 0.0};
        bool        is_turned{false};
    };

    class Vertex_corner
    {
    public:
        GEO::index_t corner       {GEO::NO_INDEX};
        std::size_t  context_facet{0};
        std::size_t  fan          {0};
    };

    // Corners of one vertex that share a stored normal.
    class Fan
    {
    public:
        GEO::vec3f  normal;
        GEO::vec3f  sum;
        std::size_t corner_count{0};
        std::size_t partner     {0};     // c_no_fan, c_all_tilted or a fan index
        float       error       {0.0f};  // of the chosen facets
        bool        is_tilted   {false}; // the normal is not that of the fan's own facets
        std::size_t support     {0};
    };

    [[nodiscard]] auto get_context_facet (GEO::index_t facet) const -> std::size_t;
    [[nodiscard]] auto fan_uses          (std::size_t user, std::size_t used) const -> bool;
    [[nodiscard]] auto add_facet_support (std::size_t context_facet, const GEO::vec3f& reference) -> std::size_t;
    [[nodiscard]] auto add_vertex_support(const GEO::vec3f& reference) -> std::size_t;
    [[nodiscard]] auto add_fan_support   (std::size_t fan, const GEO::vec3f& reference) -> std::size_t;
    void               finish_support    (Support& support);
    void               capture_vertex    (const Geometry& geometry, GEO::index_t vertex);
    void               find_fans         (const Mesh_attributes& attributes);
    void               choose_fan_facets ();
    void               add_facet_edges   (const GEO::Mesh& mesh, Context_facet& context_facet);
    void               update_edges      (const GEO::Mesh& mesh, Context_facet& context_facet) const;
    [[nodiscard]] auto get_twist         (const Support& support, const glm::dquat& arc, const glm::dvec3& axis) const -> double;
    void               turn              (Element& element) const;

    std::vector<Element>        m_corners;
    std::vector<Vertex_element> m_vertices;
    std::vector<Facet_element>  m_facets;
    std::vector<Context_facet>  m_context_facets; // ascending facets
    std::vector<Facet_edge>     m_facet_edges;
    std::vector<Support>        m_supports;
    std::vector<std::size_t>    m_support_facets; // indices of m_context_facets

    // Scratch of capture()
    std::vector<GEO::index_t>   m_scratch_facets;
    std::vector<GEO::index_t>   m_scratch_vertices;
    std::vector<Vertex_corner>  m_vertex_corners;
    std::vector<Fan>            m_fans;
};

} // namespace erhe::geometry
