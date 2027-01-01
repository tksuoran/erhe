#pragma once

#include "level/kit_blocks.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace erhe::geometry {
    class Region_2d;
    enum class Region_loop_kind : unsigned int;
    enum class Region_status : unsigned int;
}

// A 2D region as the section of a solid (doc/editor/level_kit_shapes.md "Regions").

namespace editor {

enum class Kit_region_turn : unsigned int {
    as_region = 0, // outers counter-clockwise
    reversed       // for a plane that is seen from its other side
};

class Kit_region_section
{
public:
    class Loop
    {
    public:
        uint32_t first{0}; // index into points
        uint32_t count{0};
    };

    [[nodiscard]] auto get_loop_points(const Loop& loop) const -> std::span<const glm::vec2> { return std::span{points}.subspan(loop.first, loop.count); }
    [[nodiscard]] auto get_edge_kind  (std::size_t i) const -> erhe::geometry::Region_loop_kind; // of the loop of the region that has edges[i]

    // Region_pieces::outlines: the loops of the region, but where loops touch. Then each corner of the inside has a point of its own here,
    // and a hole that touches its outer is one loop with it.
    std::vector<Loop>                                loops;
    std::vector<glm::vec2>                           points; // meters
    std::vector<uint32_t>                            region_points; // the point of the region at each point
    std::vector<uint32_t>                            edges;  // the edge of the region between each point and the next of its loop
    std::vector<std::vector<uint32_t>>               pieces; // convex, indices into points, in the direction of the outers
    std::shared_ptr<const erhe::geometry::Region_2d> region; // names its edges
    Kit_region_turn                                  turn{Kit_region_turn::as_region};
};

[[nodiscard]] auto get_kit_region_reach       (const erhe::geometry::Region_2d& region) -> float; // the greatest coordinate
[[nodiscard]] auto get_kit_least_corner_height(float reach) -> float; // meters: a corner of a piece flatter than this is lost to float

// The least corner height is in the meters of the region (region_convex_pieces()). Takes geogram_lock().
[[nodiscard]] auto make_kit_region_section(
    const std::shared_ptr<const erhe::geometry::Region_2d>& region,
    Kit_region_turn                                         turn,
    float                                                   least_corner_height,
    Kit_region_section&                                     out_section
) -> erhe::geometry::Region_status;

// Gives convex pieces the points of a section, each piece from its least point on.
void map_kit_section_pieces(std::vector<std::vector<uint32_t>>& io_pieces, std::span<const uint32_t> section_points, Kit_region_turn turn);

// Empty when the points next to each other on a loop are two for a piece of this reach. The points are those of the section or as many others.
[[nodiscard]] auto check_kit_section_points(const Kit_region_section& section, std::span<const glm::vec2> points, float reach) -> std::string;
// Empty when each piece is a strictly convex polygon around the normal, and no thinner than float tells, at these positions of the
// points; the text names a place by the points.
[[nodiscard]] auto check_kit_section_pieces(
    std::span<const std::vector<uint32_t>> pieces,
    std::span<const glm::vec2>             points,
    std::span<const glm::vec3>             positions,
    const glm::vec3&                       normal,
    float                                  reach
) -> std::string;
// The same at the points themselves, as an extrusion has them.
[[nodiscard]] auto check_kit_section_pieces(std::span<const std::vector<uint32_t>> pieces, std::span<const glm::vec2> points, Kit_region_turn turn, float reach) -> std::string;

// The ends of a solid whose sides are an open loft or sweep for each loop.
class Kit_region_ends
{
public:
    class End
    {
    public:
        std::span<const std::vector<uint32_t>> pieces{}; // as Kit_region_section::pieces; none: the end is open
        uint32_t                               slot{0};
        std::array<const char*, 2>             tags{}; // of its facets beside `cap`; null: none
    };

    std::span<const uint32_t> loop_vertices{};           // the first vertex of the sides of each loop
    uint32_t                  ring_count {2};
    uint32_t                  first_facet{0};            // of the sides
    End                       first{};                   // at the first ring, seen from behind
    End                       last {};
    Kit_loft_shading          shading{Kit_loft_shading::by_angle};
    Kit_texture_frame         flat_frame{};
};

// Tags a facet that the edge i of the section makes: `side` or `hole`, and the name of the edge.
void tag_kit_region_facets(Kit_mesh_builder& builder, const Kit_region_section& section, std::size_t i, uint32_t first_facet, uint32_t end_facet);

// The same for the sides of a loop: bands of a cell for each of its edges, which are all the facets from first_facet on.
void tag_kit_region_sides(Kit_mesh_builder& builder, const Kit_region_section& section, const Kit_region_section::Loop& loop, uint32_t band_count, uint32_t first_facet);

// Adds the ends on the vertices of the sides, with the hard edges that add_loft() makes around a polygon end.
void add_kit_region_ends(Kit_mesh_builder& builder, const Kit_region_section& section, const Kit_region_ends& ends);

} // namespace editor
