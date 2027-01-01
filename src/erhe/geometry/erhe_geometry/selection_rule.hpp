#pragma once

#include <geogram/basic/numeric.h>

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Which facets or edges of a mesh an operation takes, as a description (doc/erhe/geometry.md "Selection rules").

namespace erhe::geometry {

class Geometry;

enum class Edge_bend : unsigned int {
    both = 0,
    convex, // the facets fall away from each other, as at an edge of a box
    concave
};

// Two directions closer than this are one: added to every angle that a rule states.
inline constexpr double selection_angle_slack_degrees = 0.1;

// A facet is without area when the length of its vector area is at most this times the sum of its squared edge lengths.
inline constexpr double selection_area_slack = 1.0e-6;

// The unit normal of a facet from its vector area, or zero for a facet without area.
[[nodiscard]] auto get_facet_normal_or_zero(const glm::dvec3& vector_area, double squared_edge_lengths) -> glm::dvec3;

// The angle of two vectors of any length, in degrees.
[[nodiscard]] auto get_angle_degrees(const glm::dvec3& a, const glm::dvec3& b) -> double;

// Whether an edge is flat: inside one face. For two facets that run along it in opposite directions, from the angle of their normals.
[[nodiscard]] auto is_flat_edge_angle(double angle_degrees) -> bool;

enum class Selection_form : unsigned int {
    facets = 0,
    edges
};

class Selection_rule;
using Selection_rule_ptr = std::shared_ptr<const Selection_rule>;

// A term, or a combination of other rules. Made by the select_ functions, and never changed.
class Selection_rule
{
public:
    enum class Kind : unsigned int {
        all = 0, // terms of facets
        tag,
        slope,
        sharp,   // terms of edges
        boundary,
        between,
        outline,
        both,    // combinations
        either,
        without,
        none_of
    };

    Kind               kind         {Kind::all};
    std::string        tag;
    glm::dvec3         axis         {0.0, 1.0, 0.0}; // of a slope, a unit vector or zero
    double             least_degrees{0.0};           // of a slope
    double             most_degrees {0.0};           // of a slope; the limit of sharp
    Edge_bend          bend         {Edge_bend::both};
    Selection_rule_ptr a;
    Selection_rule_ptr b;
    bool               has_edge_term{false};
};

[[nodiscard]] auto select_all     () -> Selection_rule_ptr;
[[nodiscard]] auto select_tag     (std::string_view name) -> Selection_rule_ptr;
[[nodiscard]] auto select_normal  (const glm::dvec3& direction, double tolerance_degrees) -> Selection_rule_ptr;
[[nodiscard]] auto select_slope   (const glm::dvec3& up, double least_degrees, double most_degrees) -> Selection_rule_ptr;
[[nodiscard]] auto select_sharp   (double limit_degrees, Edge_bend bend) -> Selection_rule_ptr;
[[nodiscard]] auto select_boundary() -> Selection_rule_ptr;
[[nodiscard]] auto select_between (const Selection_rule_ptr& a, const Selection_rule_ptr& b) -> Selection_rule_ptr;
[[nodiscard]] auto select_outline (const Selection_rule_ptr& a) -> Selection_rule_ptr;
[[nodiscard]] auto select_both    (const Selection_rule_ptr& a, const Selection_rule_ptr& b) -> Selection_rule_ptr;
[[nodiscard]] auto select_either  (const Selection_rule_ptr& a, const Selection_rule_ptr& b) -> Selection_rule_ptr;
[[nodiscard]] auto select_without (const Selection_rule_ptr& a, const Selection_rule_ptr& b) -> Selection_rule_ptr;
[[nodiscard]] auto select_none_of (const Selection_rule_ptr& a) -> Selection_rule_ptr;

// The rule as text, `tag top and not sharp 30`, cut off with `...` after about max_length bytes.
[[nodiscard]] auto describe_selection_rule(const Selection_rule& rule, std::size_t max_length) -> std::string;

// The lower vertex first, as bevel_edges() and the other operations on edges take them.
using Selection_edge = std::pair<GEO::index_t, GEO::index_t>;

// Working memory of the evaluation, kept by the caller for its capacity.
class Selection_scratch
{
public:
    class Edge_use
    {
    public:
        Selection_edge edge;
        uint32_t       corner; // in the order of the mesh
        GEO::index_t   facet;
        bool           is_forward; // the facet goes from the lower to the higher vertex
    };
    class Edge
    {
    public:
        std::size_t first_use;
        std::size_t use_count;
        double      angle_degrees; // between the normals; below 0 where the edge has none
        Edge_bend   bend;          // both: neither convex nor concave
    };
    class Result
    {
    public:
        const Selection_rule* rule;
        Selection_form        form;
        std::size_t           mask;
    };

    std::vector<glm::dvec3>           facet_normals; // zero for a facet without area
    std::vector<Edge_use>             edge_uses;
    std::vector<Edge>                 edges;         // those of the mesh but the flat ones
    std::vector<std::vector<uint8_t>> masks;         // by facet or by edge
    std::size_t                       used_mask_count{0};
    std::vector<Result>               results;       // a rule that several rules share is evaluated once
};

// The facets or the edges of the mesh that the rule takes, ascending, and the tags it names that no facet has, each once.
// The mesh needs no connectivity and is only read, so threads may share it.
void evaluate_facets(
    const Selection_rule&      rule,
    const Geometry&            geometry,
    Selection_scratch&         scratch,
    std::vector<GEO::index_t>& out_facets,
    std::vector<std::string>&  out_missing_tags
);
void evaluate_edges(
    const Selection_rule&        rule,
    const Geometry&              geometry,
    Selection_scratch&           scratch,
    std::vector<Selection_edge>& out_edges,
    std::vector<std::string>&    out_missing_tags
);

} // namespace erhe::geometry
