#pragma once

#include "erhe_geometry/int128.hpp"

#include <glm/glm.hpp>

#include <compare>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// doc/erhe/region_2d.md

namespace erhe::geometry {

// Fixed-point position: 1 unit is 2^-20 m.
class Region_point
{
public:
    int64_t x{0};
    int64_t y{0};

    [[nodiscard]] auto operator<=>(const Region_point& other) const = default;
};

inline constexpr double  region_units_per_meter {1048576.0};
inline constexpr int64_t region_coordinate_limit{int64_t{1} << 42}; // largest magnitude, 4194304 m
inline constexpr int32_t region_no_name         {-1};
inline constexpr int32_t region_no_loop         {-1};
inline constexpr int32_t region_no_source       {-1};

[[nodiscard]] auto region_to_meters(const Region_point& point) -> glm::dvec2;

enum class Region_status : unsigned int {
    ok = 0,
    not_finite,         // an input number is infinite or NaN
    out_of_range,       // a coordinate beyond region_coordinate_limit
    bad_parameter,      // a parameter outside of its stated range
    no_area,            // a polyline, or the result of a transform, encloses nothing
    too_many_points,    // the chord error asks for more points than an arc may have
    clip_failed,        // Clipper2 gave no usable result
    self_intersection,  // the rounded result crosses itself
    triangulation_failed
};

[[nodiscard]] auto c_str(Region_status status) -> const char*; // a reason for the user

enum class Region_loop_kind : unsigned int {
    outer = 0, // counter-clockwise
    hole       // clockwise
};

class Region_loop
{
public:
    uint32_t         first_point{0};
    uint32_t         point_count{0};
    int32_t          parent     {region_no_loop}; // the outer of a hole; the hole an island is in
    Region_loop_kind kind       {Region_loop_kind::outer};

    [[nodiscard]] auto operator==(const Region_loop& other) const -> bool = default;
};

// Immutable set of outer loops with holes in canonical order; the default one is empty.
class Region_2d
{
public:
    [[nodiscard]] auto is_empty      () const -> bool                          { return m_loops.empty(); }
    [[nodiscard]] auto get_loops     () const -> std::span<const Region_loop>  { return m_loops; }
    [[nodiscard]] auto get_points    () const -> std::span<const Region_point> { return m_points; }
    [[nodiscard]] auto get_edge_names() const -> std::span<const int32_t>      { return m_edge_names; } // edge i starts at point i
    [[nodiscard]] auto get_names     () const -> std::span<const std::string>  { return m_names; }
    [[nodiscard]] auto get_edge_name (std::size_t point_index) const -> std::string_view; // empty: no name

    [[nodiscard]] auto operator==(const Region_2d& other) const -> bool = default;

private:
    friend class Region_builder;

    std::vector<Region_loop>  m_loops;
    std::vector<Region_point> m_points;
    std::vector<int32_t>      m_edge_names;
    std::vector<std::string>  m_names;
};

// Closed: the last edge goes back to the first point.
class Region_polyline
{
public:
    std::vector<glm::dvec2>  points;     // meters
    std::vector<std::string> edge_names; // of the edge after each point; empty, or as many as points
};

enum class Region_fill_rule : unsigned int {
    nonzero = 0, // inside: the loops wind around the point
    even_odd     // inside: an odd number of loops around the point
};

enum class Region_operation : unsigned int {
    union_ = 0,
    difference,
    intersection,
    xor_
};

enum class Region_join : unsigned int {
    miter = 0,
    round,
    bevel
};

enum class Region_corners : unsigned int {
    all = 0,
    convex,
    concave
};

class Region_offset_parameters
{
public:
    double      delta      {0.0}; // meters, negative shrinks
    Region_join join       {Region_join::miter};
    double      chord_error{0.001}; // meters
    double      miter_limit{4.0}; // longest miter as a multiple of delta; a longer one is cut at the distance delta
};

class Region_corner_parameters
{
public:
    double         size            {0.0}; // meters: radius of a fillet, length a chamfer takes of each edge
    double         chord_error     {0.001}; // meters, of fillets
    Region_corners corners         {Region_corners::all};
    double         min_turn_degrees{25.0}; // less turn is part of a curve, not a corner
};

class Region_corner_report
{
public:
    int changed_count{0};
    int kept_count   {0}; // corners left sharp as their edges are too short for the size
};

// Column vectors: p -> (x_axis * p.x) + (y_axis * p.y) + translation
class Region_transform
{
public:
    glm::dvec2 x_axis     {1.0, 0.0};
    glm::dvec2 y_axis     {0.0, 1.0};
    glm::dvec2 translation{0.0, 0.0}; // meters
};

// On another status than ok the output is untouched. Outputs may be one of the inputs.

[[nodiscard]] auto region_from_polylines(std::span<const Region_polyline> polylines, Region_fill_rule fill_rule, Region_2d& out_region) -> Region_status;
[[nodiscard]] auto region_from_polyline (const Region_polyline& polyline, Region_2d& out_region) -> Region_status; // nonzero
void               region_to_polylines  (const Region_2d& region, std::vector<Region_polyline>& out_polylines); // one per loop, in loop order

[[nodiscard]] auto region_boolean  (Region_operation operation, const Region_2d& a, const Region_2d& b, Region_2d& out_region) -> Region_status;
// out_source_edges: for each edge of the result the edge of region it is the offset of, region_no_source for a join.
[[nodiscard]] auto region_offset   (const Region_2d& region, const Region_offset_parameters& parameters, Region_2d& out_region, std::vector<int32_t>* out_source_edges = nullptr) -> Region_status;
[[nodiscard]] auto region_fillet   (const Region_2d& region, const Region_corner_parameters& parameters, Region_2d& out_region, Region_corner_report& out_report) -> Region_status;
[[nodiscard]] auto region_chamfer  (const Region_2d& region, const Region_corner_parameters& parameters, Region_2d& out_region, Region_corner_report& out_report) -> Region_status;
[[nodiscard]] auto region_simplify (const Region_2d& region, double tolerance, Region_2d& out_region) -> Region_status;
[[nodiscard]] auto region_transform(const Region_2d& region, const Region_transform& transform, Region_2d& out_region) -> Region_status;

[[nodiscard]] auto region_twice_area(const Region_2d& region) -> Int128; // in square units, exact
[[nodiscard]] auto region_area      (const Region_2d& region) -> double; // square meters
[[nodiscard]] auto region_bounds    (const Region_2d& region, glm::dvec2& out_min, glm::dvec2& out_max) -> bool; // false: empty

// For each point the first index with its position, to weld by; returns the number of positions that several loops have.
auto region_shared_points(const Region_2d& region, std::vector<uint32_t>& out_first_index) -> uint32_t;

// Cosine and sine of an angle in turns; the same bits on every platform.
[[nodiscard]] auto region_direction(double turns) -> glm::dvec2;

// Counter-clockwise from +x, symmetric to both axes; the same bits on every platform.
[[nodiscard]] auto region_ellipse_points(const glm::dvec2& center, const glm::dvec2& radii, double chord_error, std::vector<glm::dvec2>& out_points) -> Region_status;

} // namespace erhe::geometry
