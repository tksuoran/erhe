#pragma once

#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_list.hpp"

#include <glm/glm.hpp>

#include <array>
#include <string>
#include <vector>

namespace GEO { class Mesh; }
namespace erhe::geometry::shapes { class Sweep_parameters; }

namespace editor {

// The cross section of a leaf (Q2 of doc/plans/level_kit_more_shapes.md).
enum class Kit_leaf_section : unsigned int {
    flat = 0, // a thin lens
    folded,   // two thin halves sharing the midrib in a V, their outer edges lowered: a feather frond's leaflet rows
    thick     // a lens of a third of its width: a succulent leaf
};
[[nodiscard]] auto c_str(Kit_leaf_section section) -> const char*;

// The leaf coordinate a Kit_leaf's vertices take (doc/editor/level_tools.md "Wind data").
enum class Kit_leaf_x : unsigned int {
    none = 0, // 0: a stalk, a stiff or a dead leaf
    along,    // by the distance from the base: a blade or a leaf attached at its base
    across    // by the distance from the midrib: a frond's leaflet rows, its rachis 0
};

// One leaf, frond or blade: a section swept along a cubic Bezier spine, widest from widest_at to widest_end, tapered to a point.
class Kit_leaf
{
public:
    std::array<glm::vec3, 4> spine{};          // the midrib, base to tip
    Kit_leaf_section         section   {Kit_leaf_section::flat};
    float                    width     {0.2f}; // at the widest station, meters
    float                    thickness {0.02f};
    float                    fold      {0.3f}; // folded: the outer edges' drop per meter of half width
    float                    widest_at {0.4f}; // spine parameter of the widest station
    float                    widest_end{0.0f}; // the width holds from widest_at to here (an oblong blade); at most widest_at: one station
    float                    base_width{0.15f}; // share of the width at the base
    float                    roll      {0.0f}; // radians the section turns about the spine: pi / 2 stands the blade on edge
    int                      steps     {5};
    int                      across    {1};    // folded: segments across each half; above 1 the halves arch down toward their edges
    Kit_branch_w1            w1        {Kit_branch_w1::from_scope};
    Kit_leaf_x               leaf_x    {Kit_leaf_x::none};
    float                    tip_x     {1.0f}; // the leaf coordinate at the tip or the outer edge
};

// Adds the leaf's closed parts to the builder under its current slot (Kit_mesh_builder::add_mesh()); scratch is the
// generator's mesh the sweeps are made in, cleared before each, so its attributes are made once per generator run.
// The leaf maps fitted from its sweep's grid, its walls by Kit_mesh_builder::map_fitted().
void add_leaf(Kit_mesh_builder& builder, const Kit_leaf& leaf, GEO::Mesh& scratch);

// Empty when the leaf can be made.
[[nodiscard]] auto check_kit_leaf(const Kit_leaf& leaf) -> std::string;

// add_leaf() with the spine placed by the frame.
class Kit_leaf_part : public Kit_part_block
{
public:
    explicit Kit_leaf_part(const Kit_leaf& leaf);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;

private:
    Kit_leaf m_leaf;
};

// A tube of a regular section along a Bezier curve, with flat ends or a last radius of 0: a trunk, a nut.
class Kit_tube
{
public:
    std::vector<glm::vec3> spine;         // the control points: a line has two
    int                    sides {6};
    float                  radius{0.1f};
    std::vector<glm::vec2> taper;         // (t, share of the radius), t rising from 0 to 1
    int                    steps {8};
    float                  widest{0.0f};  // the share of the radius whose length around the texture has; 0: the widest of the taper
    float                  around{0.0f};  // that length at the share 1, meters; 0: that of the circle
    Kit_branch_w1          w1    {Kit_branch_w1::from_scope};
};
void add_kit_tube(Kit_mesh_builder& builder, const Kit_tube& tube, GEO::Mesh& scratch);
[[nodiscard]] auto check_kit_tube(const Kit_tube& tube) -> std::string;

// add_kit_tube() with the spine placed by the frame.
class Kit_tube_part : public Kit_part_block
{
public:
    explicit Kit_tube_part(Kit_tube&& tube);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;

private:
    Kit_tube m_tube;
};

// Sweeps into the scratch mesh and adds it to the builder, mapped as wood; by_arc_length gives each station its arc
// length share as w1. around_length and widest_scale state the profile's size from the dimensions, 0 to measure it.
void add_kit_sweep(
    Kit_mesh_builder&                               builder,
    const erhe::geometry::shapes::Sweep_parameters& parameters,
    GEO::Mesh&                                      scratch,
    Kit_branch_w1                                   w1            = Kit_branch_w1::from_scope,
    float                                           around_length = 0.0f,
    float                                           widest_scale  = 0.0f
);

} // namespace editor
