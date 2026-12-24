#pragma once

#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_blocks.hpp"
#include "level/kit_part_list.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

// Leaves whose midrib is an arc in an upright plane, blocks of the level kit (doc/editor/level_kit_shapes.md "Building blocks").

namespace editor {

class Kit_leaf_arc_frame
{
public:
    glm::vec3 center;
    glm::vec3 along;
    glm::vec3 up;
    glm::vec3 side; // up x along
};

// A midrib in the vertical plane of `out`, whose direction turns from elevation_0 at the base to elevation_1 at the tip.
class Kit_leaf_arc
{
public:
    // At the share s of the length.
    [[nodiscard]] auto get_frame     (float s) const -> Kit_leaf_arc_frame;
    [[nodiscard]] auto get_arc_length() const -> Kit_arc_length;
    // Sets the descent so that the tip ends no lower than lowest: the largest share that keeps it.
    void fit(float lowest);

    glm::vec3 base       {0.0f};
    glm::vec3 out        {1.0f, 0.0f, 0.0f}; // unit, horizontal
    float     length     {1.0f};
    float     elevation_0{0.0f};             // radians above the horizontal
    float     elevation_1{0.0f};
    float     power      {1.0f};             // above 1 the base stays straight and the end bends
    float     roll       {0.0f};             // radians the section turns about the midrib, all along
    float     twist      {0.0f};             // and further by the tip
    float     descent    {1.0f};             // where the midrib descends it does so by this share
    int       steps      {12};               // of the sum that gives a point

private:
    [[nodiscard]] auto get_elevation(float s) const -> float;
    [[nodiscard]] auto get_velocity (float s) const -> glm::vec2; // (outward, upward), before normalization
};
[[nodiscard]] auto check_kit_leaf_arc(const Kit_leaf_arc& arc) -> std::string;

// A ring of a ribbon at a share of its arc; the lengths are shares of the ribbon's scale.
class Kit_ribbon_station
{
public:
    float at        {0.0f};
    float half_width{0.0f};
    float lift      {0.0f}; // of the two edges over the midrib
    float depth     {0.0f}; // of the keel under the midrib
    int   slot      {c_kit_part_own_slot}; // of the band to the next one, of the last one the tip's
};

enum class Kit_ribbon_section : unsigned int {
    keeled = 0, // the two edges and the keel
    ridged      // the two edges, the midrib and the keel
};

enum class Kit_ribbon_skin : unsigned int {
    leaf = 0, // the edges are sharp, one image from the base to the tip
    creased,  // all lines are sharp, one image
    round     // no line is sharp, the texture runs around: a stalk
};

enum class Kit_ribbon_foot : unsigned int {
    tapered = 0, // a point close behind the first station
    blunt,       // a point half its size behind it
    on_ground    // a point at y = 0 under the arc's base
};

// A closed strip of rings along an arc, pointed at both ends.
class Kit_ribbon
{
public:
    Kit_leaf_arc                        arc;
    std::span<const Kit_ribbon_station> stations;
    Kit_ribbon_section                  section       {Kit_ribbon_section::keeled};
    Kit_ribbon_skin                     skin          {Kit_ribbon_skin::leaf};
    Kit_ribbon_foot                     foot          {Kit_ribbon_foot::tapered};
    float                               scale         {1.0f}; // meters of a station's 1
    float                               detail        {1.0f}; // the factor the count of stations follows (get_kit_detail_factor())
    int                                 least_stations{3};
    Kit_branch_w1                       w1            {Kit_branch_w1::from_scope};
};
// Returns the first vertex.
auto add_kit_ribbon(Kit_mesh_builder& builder, const Kit_ribbon& ribbon) -> uint32_t;
[[nodiscard]] auto check_kit_ribbon(const Kit_ribbon& ribbon) -> std::string;

// A pair of leaflets, one to each side.
class Kit_leaflet_pair
{
public:
    float at    {0.0f}; // share of the arc
    float length{0.1f};
    float sweep {0.0f}; // radians they point toward the tip
};

// A pinnate frond: a three-sided rachis along the arc and pairs of leaflets, each a low tetrahedron with a ridge.
class Kit_frond
{
public:
    Kit_leaf_arc                      arc;
    std::span<const Kit_leaflet_pair> leaflets;
    float                             rachis_width {0.01f}; // half width at the base
    float                             leaflet_width{0.01f}; // half width at the root
    float                             rise         {0.0f};  // radians the leaflets stand out of the rachis' plane
    float                             sag          {0.0f};  // their tips' drop, share of their length
    float                             tip_x        {1.0f};  // the leaf coordinate at a leaflet's tip, 0 on the rachis
    Kit_branch_w1                     w1           {Kit_branch_w1::from_scope}; // by_arc_length: a pair follows the rachis where it leaves it
};
void add_kit_frond(Kit_mesh_builder& builder, const Kit_frond& frond);
[[nodiscard]] auto check_kit_frond(const Kit_frond& frond) -> std::string;

// A small leaf of six facets: a flat top over a keel, pointed at both ends.
class Kit_pointed_leaf
{
public:
    glm::vec3 base  {0.0f};
    glm::vec3 out   {1.0f, 0.0f, 0.0f}; // unit, horizontal
    float     length{0.3f};
    float     width {0.07f};
    float     lift  {0.1f}; // of its middle over the base, a share of the length
    float     droop {0.4f}; // of its tip under the height of its middle, a share of the length
};
void add_kit_pointed_leaf(Kit_mesh_builder& builder, const Kit_pointed_leaf& leaf);
[[nodiscard]] auto check_kit_pointed_leaf(const Kit_pointed_leaf& leaf) -> std::string;

// Scales the points' heights about pivot_y, which is above floor_y, so that none lies under floor_y.
void flatten_kit_points(std::span<glm::vec3> points, float pivot_y, float floor_y);

// add_kit_ribbon() in a frame.
class Kit_ribbon_part : public Kit_part_block
{
public:
    // The stations of the ribbon are not read.
    Kit_ribbon_part(const Kit_ribbon& ribbon, std::vector<Kit_ribbon_station>&& stations);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;
    [[nodiscard]] auto get_slot_count() const -> std::size_t override;

private:
    std::vector<Kit_ribbon_station> m_stations;
    Kit_ribbon                      m_ribbon;
};

// add_kit_frond() in a frame.
class Kit_frond_part : public Kit_part_block
{
public:
    // The leaflets of the frond are not read.
    Kit_frond_part(const Kit_frond& frond, std::vector<Kit_leaflet_pair>&& leaflets);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;

private:
    std::vector<Kit_leaflet_pair> m_leaflets;
    Kit_frond                     m_frond;
};

// add_kit_pointed_leaf() in a frame.
class Kit_pointed_leaf_part : public Kit_part_block
{
public:
    explicit Kit_pointed_leaf_part(const Kit_pointed_leaf& leaf);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;

private:
    Kit_pointed_leaf m_leaf;
};

} // namespace editor
