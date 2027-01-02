#pragma once

#include <geogram/basic/numeric.h>
#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <limits>
#include <span>
#include <vector>

namespace erhe::geometry {
    class Edit_mesh;
    class Geometry;
}

namespace erhe::geometry::operation {

// The limit of an amount that moves vertices on straight lines, and the weld at it (doc/erhe/geometry.md "Bevel limit").

// Three points whose sines are below this for every amount stay on one line.
inline constexpr double c_limit_straight = 1e-5;

// A float place or direction is off by less than this share of the largest one of its polygon.
inline constexpr double c_limit_rounding = 1e-6;

// Two points closer than this share of the way they came have met.
inline constexpr double c_limit_meet = 1e-5;

// Amounts closer than this share are one amount.
inline constexpr double c_limit_tie = 1e-6;

// An amount this share below the limit is at the limit: the limit is a float.
inline constexpr float c_limit_snap = 1e-5f;

// At the limit, vertices closer than this share of the size of the mesh have met, whatever way they came: float positions
// tell no less.
inline constexpr double c_weld_distance = 1e-6;

inline constexpr int c_max_weld_passes = 64;

// A vertex of a facet in the plane of the facet: origin + amount * direction.
class Limit_point
{
public:
    glm::dvec2 origin   {0.0};
    glm::dvec2 direction{0.0};
    bool       is_edge  {false}; // from here to the next point runs an edge of the source that is not flat
};

enum class Limit_event_kind : unsigned int
{
    none = 0,
    edge, // the edge of the source from point `edge` to the next one loses its length
    facet // a point reaches another point or edge of the facet, or a flat edge loses its length
};

class Limit_event
{
public:
    double           amount{std::numeric_limits<double>::infinity()};
    Limit_event_kind kind  {Limit_event_kind::none};
    std::size_t      edge  {0};
    bool             is_new{false}; // set by get_polygon_limit()
};

// The roots above zero of c0 + c1 a + c2 a^2, rising; a root at zero is the start and no root.
[[nodiscard]] auto get_positive_roots(double c0, double c1, double c2, std::array<double, 2>& out_roots) -> int;

// Lowers `event` to the least amount at which the polygon degenerates: two points meet, or a point reaches an edge.
void get_polygon_limit(std::span<const Limit_point> points, Limit_event& event);

// A vertex that the operation made, and its direction per unit amount.
class Limit_vertex
{
public:
    GEO::index_t vertex{GEO::NO_INDEX};
    glm::dvec3   direction{0.0};
};

// A facet that the weld cut off another one.
class Limit_piece
{
public:
    GEO::index_t facet   {GEO::NO_INDEX};
    GEO::index_t cut_from{GEO::NO_INDEX};
};

// Welds the new vertices that met another vertex or an edge of their facet at the amount, which drops the facets left
// without area. out_pieces gets the facets that the weld cut off, in the order of the cuts. False when the passes did not
// end it.
[[nodiscard]] auto weld_at_limit(Edit_mesh& edit_mesh, std::span<const Limit_vertex> new_vertices, double amount, std::vector<Limit_piece>& out_pieces) -> bool;

// Adds to `facets` every piece that was cut from one of them, and removes the facets that are gone.
void follow_weld(const Edit_mesh& edit_mesh, std::span<const Limit_piece> pieces, std::vector<GEO::index_t>& facets);

// Whether a weld left a mesh to go on with: what changed has area, is closed where the source is, has no edge of more
// than two facets that the source has none of, no two facets that lie on each other at an edge, and no two vertices at
// one place, which are surfaces that met and were not joined. is_changed is by facet of welded: the facets that the
// operation moved or made. Both meshes have edges. False: out_facet, where given, is a facet of welded at the fault.
enum class Weld_fins : unsigned int {
    as_source, // an edge of more than two facets is a fault where the source has none
    allowed    // the caller has looked at those edges itself
};
[[nodiscard]] auto is_sound_weld(const Geometry& source, const Geometry& welded, const std::vector<bool>& is_changed, GEO::index_t* out_facet = nullptr, Weld_fins fins = Weld_fins::as_source) -> bool;

// The clamp stops at this share of a limit whose weld leaves no sound mesh, and of a reach, so that every facet keeps an area.
inline constexpr float c_limit_stop = 0.999f;

} // namespace erhe::geometry::operation
