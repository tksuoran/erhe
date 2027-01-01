#pragma once

#include "level/kit_blocks.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_list.hpp"
#include "level/kit_profile.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace erhe::geometry { class Region_2d; }

namespace editor {

class Kit_region_section;

// What the part nodes take.
constexpr int c_min_kit_part_segments = 3;
constexpr int c_max_kit_part_segments = 256;
constexpr int c_last_kit_part_slot    = 15;

// Of the pins that take a factor of get_kit_detail_factor(); empty when a count can follow it.
[[nodiscard]] auto check_kit_detail_factor(float factor) -> std::string;

// Of a width or a length of a piece whose points are up to reach from the origin; empty when its points stay apart.
[[nodiscard]] auto get_kit_reach(std::span<const glm::vec3> points) -> float; // the greatest coordinate
[[nodiscard]] auto check_kit_reach     (float reach) -> std::string;
[[nodiscard]] auto check_kit_texture_frame(const glm::mat4& frame) -> std::string; // a texture coordinate from it is finite
[[nodiscard]] auto check_kit_piece_size(const char* name, float size, float reach) -> std::string;

// The most points of a list in space: the rings of a loft, the stations of a sweep.
constexpr std::size_t c_max_kit_points = 4096;

// What the texture frame of a part is in.
enum class Kit_map_space : unsigned int {
    part = 0, // the part's coordinates: every copy of the part has the same map
    piece     // the piece's coordinates: one map runs on over the copies; the piece's own axes when no frame is given
};
[[nodiscard]] auto c_str(Kit_map_space space) -> const char*;

// Kit_mesh_builder::add_box(frame, lo, hi, map).
class Kit_box_part : public Kit_part_block
{
public:
    Kit_box_part(const glm::vec3& lo, const glm::vec3& hi, const Kit_box_map& map, Kit_map_space map_space);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;

private:
    glm::vec3     m_lo;
    glm::vec3     m_hi;
    Kit_box_map   m_map;
    Kit_map_space m_map_space;
};

// add_prism(frame, segments, radius, y0, y1, phase).
class Kit_prism_part : public Kit_part_block
{
public:
    Kit_prism_part(int segments, float radius, float y0, float y1, Kit_lathe_phase phase);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;

private:
    int             m_segments;
    float           m_radius;
    float           m_y0;
    float           m_y1;
    Kit_lathe_phase m_phase;
};

// add_lathe(frame, lathe) with the rings (radius, y) and the slots of the profile, and the outline (x, z) of the plan when there is one.
// The x of the scales is the share of the radius of each point around, when there are some.
class Kit_lathe_part : public Kit_part_block
{
public:
    // The rings, the plan and the other spans of lathe are not read.
    Kit_lathe_part(
        const std::shared_ptr<const Kit_profile>& profile,
        const std::shared_ptr<const Kit_profile>& plan,
        const std::shared_ptr<const Kit_profile>& scales,
        const Kit_lathe&                          lathe
    );
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;

    [[nodiscard]] auto get_slot_count  () const -> std::size_t override;
    [[nodiscard]] auto get_lathe       () const -> const Kit_lathe& { return m_lathe; } // without spans
    [[nodiscard]] auto get_around_count() const -> uint32_t; // the cells around

private:
    std::vector<Kit_lathe_ring>        m_rings;
    std::shared_ptr<const Kit_profile> m_plan;
    std::vector<float>                 m_point_scales;
    Kit_lathe                          m_lathe; // without spans
    std::vector<int>                   m_slots; // as Kit_profile::slots
};

// What an extrusion ends in at its back.
enum class Kit_extrusion_end : unsigned int {
    flat = 0, // the outline moved along the axis
    point     // a point: a pyramid
};
[[nodiscard]] auto c_str(Kit_extrusion_end end) -> const char*;
[[nodiscard]] auto c_str(Kit_extrusion_map map) -> const char*;

// Where an extrusion lies in its frame. The points of its outline are (z, y) for the axis x, (x, z) for y and (x, y) for z.
class Kit_extrusion_shape
{
public:
    Kit_axis                           axis {Kit_axis::z};
    float                              front{0.0f}; // along the axis; the front faces away from the back
    float                              back {0.0f};
    Kit_extrusion_end                  end  {Kit_extrusion_end::flat};
    glm::vec2                          point{0.0f}; // of the end, as the points of the outline
    Kit_extrusion_map                  map  {Kit_extrusion_map::around};
    Kit_map_space                      map_space{Kit_map_space::part}; // of the two ends
    std::vector<std::vector<uint32_t>> pieces;                         // the convex ones of a concave outline
    int                                front_slot{c_kit_part_own_slot};
    int                                back_slot {c_kit_part_own_slot};
    std::shared_ptr<const Kit_region_section> region; // that the outline and the pieces come from, for its edges; else null
};

[[nodiscard]] auto get_kit_extrusion_point(Kit_axis axis, const glm::vec2& point, float along) -> glm::vec3;
// Empty when the outline and the shape make a solid, whose outline runs counter-clockwise seen from the front.
[[nodiscard]] auto check_kit_extrusion(const Kit_profile& outline, const Kit_extrusion_shape& shape) -> std::string;

// add_extrusion() of an outline in the frame.
class Kit_extrusion_part : public Kit_part_block
{
public:
    Kit_extrusion_part(const std::shared_ptr<const Kit_profile>& outline, const Kit_extrusion_shape& shape);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;
    [[nodiscard]] auto get_slot_count() const -> std::size_t override;
    [[nodiscard]] auto get_shape() const -> const Kit_extrusion_shape& { return m_shape; }

private:
    std::shared_ptr<const Kit_profile> m_outline;
    Kit_extrusion_shape                m_shape;
};

[[nodiscard]] auto c_str(Kit_loft_cell cell) -> const char*;
[[nodiscard]] auto c_str(Kit_loft_shading shading) -> const char*;

// What a loft ends in, of those of Kit_loft_end that a part states.
enum class Kit_loft_part_end : unsigned int {
    polygon = 0, // the ring's polygon, or its convex pieces
    point,       // triangles to a point
    open,        // nothing
    loop         // the last ring joins the first; of either end it is of both
};
[[nodiscard]] auto c_str(Kit_loft_part_end end) -> const char*;

enum class Kit_loft_part_map : unsigned int {
    around = 0, // s around the rings, t from the last ring toward the first
    along       // s along the rings, t around
};
[[nodiscard]] auto c_str(Kit_loft_part_map map) -> const char*;

// The texture's length around the rings of a loft and each point's share of it.
enum class Kit_loft_around : unsigned int {
    longest_ring = 0, // as measured along the longest ring
    widest_cell,      // get_kit_widest_cell_s()
    all_rings         // get_kit_ring_shares(), the length that of the longest ring
};
[[nodiscard]] auto c_str(Kit_loft_around around) -> const char*;

// The texture's length along the rings of a loft or the stations of a sweep.
enum class Kit_along : unsigned int {
    middle = 0,   // the block's own: the mean step of a loft's rings, the step of a sweep's centers
    longest_cell, // get_kit_longest_cell_t(); on a loop scaled to a whole number of tiles
    profile       // the length along the points of a profile, one for each ring or every k-th of more
};
[[nodiscard]] auto c_str(Kit_along along) -> const char*;

constexpr int c_kit_loft_seam_by_rule = -1; // get_kit_loft_texture_seam_point()

// add_loft() of closed rings of points in the frame, besides the points.
class Kit_loft_shape
{
public:
    [[nodiscard]] auto is_loop() const -> bool;

    int                                ring_points {4};
    Kit_loft_part_end                  first_end   {Kit_loft_part_end::polygon};
    Kit_loft_part_end                  last_end    {Kit_loft_part_end::polygon};
    glm::vec3                          first_point {0.0f}; // of an end in a point
    glm::vec3                          last_point  {0.0f};
    std::vector<std::vector<uint32_t>> pieces;             // the convex ones of the polygon ends, as at the last end
    std::vector<Kit_loft_cell>         cells;              // band after band; empty: quads
    std::vector<uint32_t>              hard_rings;
    std::vector<uint32_t>              hard_lines;         // points of a ring whose lines from ring to ring are hard edges
    Kit_loft_part_map                  map          {Kit_loft_part_map::around};
    Kit_loft_around                    around       {Kit_loft_around::longest_ring};
    float                              around_length{0.0f}; // metres; 0: by around
    Kit_along                          along        {Kit_along::middle};
    float                              along_length {0.0f}; // of the longest_cell, metres; 0: as measured
    std::vector<float>                 point_s;            // when given: each point's share of the way around, in place of around's
    std::vector<float>                 ring_t;             // when given: each ring's metres along, a loop's closing one too, in place of along's
    std::vector<float>                 end_t;              // with ring_t: those of the points of the two ends
    std::vector<float>                 ring_w1;            // when given: each ring's w1 on a wind branch, 0 to 1; a point of an end has that of its ring
    std::vector<int>                   cell_slots;         // when given: per cell, band after band, then per cell of the ends in a point
    int                                seam_point   {c_kit_loft_seam_by_rule};
    int                                first_slot   {c_kit_part_own_slot}; // own: that of the band beside the end
    int                                last_slot    {c_kit_part_own_slot};
};

// Empty when they make a loft; the profile, which may be null, gives the bands their slots and the lengths along.
[[nodiscard]] auto check_kit_loft(const std::vector<glm::vec3>& points, const Kit_loft_shape& shape, const Kit_profile* profile) -> std::string;

class Kit_loft_part : public Kit_part_block
{
public:
    Kit_loft_part(const std::shared_ptr<const std::vector<glm::vec3>>& points, const std::shared_ptr<const Kit_profile>& profile, Kit_loft_shape&& shape);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;
    [[nodiscard]] auto get_slot_count() const -> std::size_t override;

private:
    std::shared_ptr<const std::vector<glm::vec3>> m_points; // ring after ring
    std::shared_ptr<const Kit_profile>            m_profile;
    Kit_loft_shape                                m_shape;
};

// The section of a wire in shares of its half size, counter-clockwise in (side, up).
[[nodiscard]] auto get_kit_wire_section() -> const std::vector<glm::vec2>&;

// add_sweep() of an open path in the frame; add_kit_wire() is one of the wire section in diagonal_a cells.
class Kit_sweep_shape
{
public:
    std::vector<Kit_sweep_station> stations;
    std::vector<glm::vec2>         section;
    std::shared_ptr<const Kit_region_section> region; // in place of section, with holes and concave outlines; its points in meters are the factors
    Kit_loft_cell                  cell   {Kit_loft_cell::quad};
    Kit_loft_shading               shading{Kit_loft_shading::by_angle};
    Kit_along                      along  {Kit_along::middle};
};
[[nodiscard]] auto check_kit_sweep(const Kit_sweep_shape& shape, const Kit_profile* profile) -> std::string;
// Of a region: the way around its loops that makes the stations a solid, whichever side of the path the side vectors are on.
[[nodiscard]] auto make_kit_sweep_region(const std::shared_ptr<const erhe::geometry::Region_2d>& region, Kit_sweep_shape& io_shape) -> std::string;

class Kit_sweep_part : public Kit_part_block
{
public:
    Kit_sweep_part(const std::shared_ptr<const Kit_profile>& profile, Kit_sweep_shape&& shape);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;
    [[nodiscard]] auto get_shape() const -> const Kit_sweep_shape& { return m_shape; }

private:
    std::shared_ptr<const Kit_profile> m_profile;
    Kit_sweep_shape                    m_shape;
};

// add_kit_bored_plate() of an outline (x, z) around the frame's y, counter-clockwise seen from +y.
class Kit_bored_plate_shape
{
public:
    float bore  {0.25f}; // its radius
    float low_y {0.0f};
    float high_y{0.25f};
};
[[nodiscard]] auto check_kit_bored_plate(const Kit_profile& outline, const Kit_bored_plate_shape& shape) -> std::string;

class Kit_bored_plate_part : public Kit_part_block
{
public:
    Kit_bored_plate_part(const std::shared_ptr<const Kit_profile>& outline, const Kit_bored_plate_shape& shape);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;

private:
    std::shared_ptr<const Kit_profile> m_outline;
    Kit_bored_plate_shape              m_shape;
};

// How a facet of a faces part takes its texture coordinates.
enum class Kit_faces_map : unsigned int {
    planar = 0, // Kit_mesh_builder::map_planar()
    projected,  // map_projected_sides()
    unrolled,   // map_unrolled()
    first_edge, // map_first_edge()
    given       // those of its points
};
[[nodiscard]] auto c_str(Kit_faces_map map) -> const char*;

enum class Kit_faces_edges : unsigned int {
    by_angle = 0, // the edges stated hard, and the sharper ones that reach them
    around_faces, // each flat face has hard edges all around, also where another part goes on
    named         // the edges stated hard alone: the others shade smooth where they reach one
};
[[nodiscard]] auto c_str(Kit_faces_edges edges) -> const char*;

// Where a list of facets has an entry from, for a message.
class Kit_facet_source
{
public:
    uint32_t row{0};
    uint32_t i  {0};
    uint32_t j  {0};
};

class Kit_facet
{
public:
    uint32_t                     first_corner{0};
    uint32_t                     corner_count{0};
    int                          slot        {c_kit_part_own_slot};
    std::optional<Kit_faces_map> map; // empty: that of the part
    Kit_facet_source             source;
};

class Kit_hard_edge
{
public:
    uint32_t         a{0};
    uint32_t         b{0};
    Kit_facet_source source;
};

// Facets over a list of points, counter-clockwise seen from outside, and the edges between points stated hard.
class Kit_facet_list
{
public:
    std::vector<uint32_t>      corners;
    std::vector<Kit_facet>     facets;
    std::vector<Kit_hard_edge> hard_edges;
};

class Kit_faces_shape
{
public:
    Kit_faces_map                    map          {Kit_faces_map::planar};
    Kit_faces_edges                  edges        {Kit_faces_edges::by_angle};
    std::optional<Kit_texture_frame> texture_frame{};                    // empty: that of the part, or the piece's axes in its space
    Kit_map_space                    map_space    {Kit_map_space::part};
    float                            s_period     {0.0f};                // of the facets that are given theirs; metres, 0 for none
    float                            t_period     {0.0f};
};
// texture_points, which may be null, has the (s, t) of each point in x and y. Empty when the facets can be made.
[[nodiscard]] auto check_kit_faces(const std::vector<glm::vec3>& points, const std::vector<glm::vec3>* texture_points, const Kit_facet_list& facets, const Kit_faces_shape& shape) -> std::string;

// The points that a facet uses, in their order, and the facets.
class Kit_faces_part : public Kit_part_block
{
public:
    Kit_faces_part(
        const std::shared_ptr<const std::vector<glm::vec3>>& points,
        const std::shared_ptr<const std::vector<glm::vec3>>& texture_points,
        const std::shared_ptr<const Kit_facet_list>&         facets,
        const Kit_faces_shape&                               shape
    );
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;
    [[nodiscard]] auto get_slot_count() const -> std::size_t override;
    [[nodiscard]] auto get_facets() const -> const Kit_facet_list& { return *m_facets; }

private:
    [[nodiscard]] auto get_texture_frame(const Kit_frame& frame, const Kit_part_placement& placement) const -> Kit_texture_frame;

    std::shared_ptr<const std::vector<glm::vec3>> m_points;
    std::shared_ptr<const std::vector<glm::vec3>> m_texture_points;
    std::shared_ptr<const Kit_facet_list>         m_facets;
    Kit_faces_shape                               m_shape;
};

// Whether two points lie so close that check_kit_mesh() takes them for one. The extent counts as a meter at least. Returns the
// first of the two neighbors, else the count.
[[nodiscard]] auto find_doubled_kit_point(const std::vector<glm::vec2>& points, Kit_loft_wrap wrap) -> std::size_t;
[[nodiscard]] auto get_doubled_kit_area(const std::vector<glm::vec2>& points) -> float;

enum class Kit_shell_folds : unsigned int {
    none = 0,
    all,      // to every point of the rim: a pleated fan
    first     // to its first point: the midrib of a blade
};

// add_leaf_shell() over points in the frame: the hub, then the rim counter-clockwise about the normal.
class Kit_leaf_shell_shape
{
public:
    glm::vec3       direction{1.0f, 0.0f, 0.0f}; // from the hub toward the tip
    glm::vec3       normal   {0.0f, 1.0f, 0.0f}; // of the upper face
    float           thickness{0.01f};
    Kit_shell_rim   rim      {Kit_shell_rim::closed};
    Kit_shell_folds folds    {Kit_shell_folds::none};
    // Where the image lies along the direction from the hub, and how far to each side; without a half width it bounds the points.
    float           image_from      {0.0f};
    float           image_to        {0.0f};
    float           image_half_width{0.0f};
    float           tip_x           {0.0f}; // the leaf coordinate at the farthest point of the rim, 0 at the hub
};
[[nodiscard]] auto check_kit_leaf_shell(const std::vector<glm::vec3>& points, const Kit_leaf_shell_shape& shape) -> std::string;

class Kit_leaf_shell_part : public Kit_part_block
{
public:
    Kit_leaf_shell_part(const std::shared_ptr<const std::vector<glm::vec3>>& points, const Kit_leaf_shell_shape& shape);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;

private:
    std::shared_ptr<const std::vector<glm::vec3>> m_points;
    Kit_leaf_shell_shape                          m_shape;
};

// The polygons of a geometry; the frame places them.
class Kit_mesh_part : public Kit_part_block
{
public:
    explicit Kit_mesh_part(Kit_mesh_copy&& mesh);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;
    [[nodiscard]] auto has_wind_branch() const -> bool override;

private:
    const Kit_mesh_copy m_mesh;
};

} // namespace editor
