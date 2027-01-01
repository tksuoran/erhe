#pragma once

#include "erhe_geometry/region_2d.hpp"

#include <cstddef>
#include <span>
#include <string>
#include <vector>

// Internal to erhe::geometry: closed fixed-point curves to a canonical region (doc/erhe/region_2d.md "Canonical form").

namespace erhe::geometry {

// 1, 0, -1: c is left of, on, right of the line from a to b. Exact.
[[nodiscard]] auto region_orientation(const Region_point& a, const Region_point& b, const Region_point& c) -> int;

// Twice the signed area of a closed curve. Exact.
[[nodiscard]] auto region_twice_area(std::span<const Region_point> points) -> Int128;

// A closed curve that may cross itself and others.
class Region_curve
{
public:
    void add(const Region_point& point, int32_t name_of_next_edge, int32_t source_of_next_edge = region_no_source);
    void close(); // drops a last point that equals the first

    std::vector<Region_point> points;
    std::vector<int32_t>      edge_names;
    std::vector<int32_t>      edge_sources; // numbers of the caller, for build() to give back
};

class Region_builder
{
public:
    enum class Winding : unsigned int {
        positive = 0,
        nonzero,
        even_odd
    };

    // Names index `names`. An edge that lies on several input edges gets the first name of a, then of b.
    [[nodiscard]] static auto build(
        Region_operation                operation,
        Winding                         winding,
        std::span<const Region_curve>   a,
        std::span<const Region_curve>   b,
        const std::vector<std::string>& names,
        Region_2d&                      out_region,
        std::vector<int32_t>*           out_edge_sources = nullptr // for each edge of the result
    ) -> Region_status;

private:
    class Edge
    {
    public:
        Region_point p;
        Region_point q;
        int32_t      name  {region_no_name};
        int32_t      source{region_no_source};

        [[nodiscard]] auto operator<=>(const Edge& other) const = default;
    };

    class Contact
    {
    public:
        std::size_t  edge;
        Region_point point;
    };

    enum class Contact_rule : unsigned int {
        snap = 0,       // for input: points within snap_distance are on an edge, and edges may cross
        exact_no_cross  // for results: points on the line are, and edges that cross are refused
    };

    [[nodiscard]] static auto find_contacts    (const std::vector<Edge>& edges, Contact_rule rule, std::vector<Contact>& out_contacts) -> Region_status;
    [[nodiscard]] static auto split_at_contacts(std::vector<Edge>& edges) -> Region_status;
    [[nodiscard]] static auto cancel_opposites (std::vector<Edge>& edges) -> Region_status;
    static void               assign_names     (std::vector<Edge>& edges, const std::vector<Edge>& sources);
    static void               join_collinear   (std::vector<Edge>& edges);
    [[nodiscard]] static auto make_loops       (const std::vector<Edge>& edges, const std::vector<std::string>& names, Region_2d& out_region, std::vector<int32_t>* out_edge_sources) -> Region_status;
};

} // namespace erhe::geometry
