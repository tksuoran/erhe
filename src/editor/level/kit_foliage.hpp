#pragma once

#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_list.hpp"
#include "level/kit_random.hpp"

#include <glm/glm.hpp>

#include <array>
#include <string>
#include <vector>

// The pieces of trees and bushes, blocks of the level kit (doc/editor/level_kit_shapes.md "Building blocks").

namespace editor {

// A flat clump stands on its base ring at the center's height.
enum class Kit_clump_base : unsigned int { round = 0, flat };
[[nodiscard]] auto c_str(Kit_clump_base base) -> const char*;

// A lumpy closed clump of leaves about its center.
class Kit_foliage_clump
{
public:
    Kit_clump_base base   {Kit_clump_base::round};
    glm::vec3      center {0.0f};
    glm::vec3      radii  {0.3f, 0.25f, 0.3f};
    glm::vec3      carrier{0.0f, -1.0f, 0.0f}; // the wood that holds it: the leaf coordinate is 0 on the side toward it, 1 at the far side
    float          detail {1.0f};              // a factor, as of the others below: get_kit_detail_factor()
};
constexpr int c_kit_clump_draw_count = 51;
void add_kit_foliage_clump(Kit_mesh_builder& builder, const Kit_frame& frame, Kit_random& random, const Kit_foliage_clump& clump);

// A tier of a conifer: a skirt with a ragged drooping edge, hollow underneath, closed about the trunk. Each column of
// the skirt (inner, rim and upper point) is a level 1 branch from the base to its rim point.
class Kit_foliage_tier
{
public:
    glm::vec3 base  {0.0f}; // on the trunk's axis
    float     radius{1.0f};
    float     height{1.0f};
    float     droop {0.1f}; // the most the rim hangs under the base
    float     phase {0.0f}; // of the first column's branch, turns
    float     detail{1.0f};
};
constexpr int c_kit_tier_draw_count = 55;
void add_kit_foliage_tier(Kit_mesh_builder& builder, const Kit_frame& frame, Kit_random& random, const Kit_foliage_tier& tier);

// Rings from a lobed root flare on the ground at the origin up to a point.
class Kit_trunk
{
public:
    // The axis at the share t of the height: the bend grows with the square of the height.
    [[nodiscard]] auto center(const float t) const -> glm::vec3
    {
        return glm::vec3{bend.x * t * t, t * height, bend.z * t * t};
    }

    float     height{1.0f};
    float     radius{0.1f}; // above the root flare
    glm::vec3 bend  {0.0f}; // the top's horizontal drift
    float     detail{1.0f};
};
constexpr int c_kit_trunk_draw_count = 8;
void add_kit_trunk(Kit_mesh_builder& builder, const Kit_frame& frame, Kit_random& random, const Kit_trunk& trunk);

class Kit_stem_station
{
public:
    float t     {0.0f}; // share of the height
    float radius{1.0f}; // share of the stem's
    float flare {0.0f}; // share of it that the root lobes take
};

// Rings through stations from the ground at the origin up to a low point; scales move the points of a ring out and in by turns.
class Kit_stem
{
public:
    [[nodiscard]] auto get_top() const -> glm::vec3 { return glm::vec3{lean.x, height, lean.z}; }

    std::vector<Kit_stem_station> stations;
    int                           sides {7}; // at the default detail, one draw each
    float                         radius{0.1f};
    float                         height{1.0f};
    glm::vec3                     lean  {0.0f}; // the top's horizontal drift, which grows with the square of the height
    float                         scales{0.0f}; // share of the radius
    float                         detail{1.0f};
};
void add_kit_stem(Kit_mesh_builder& builder, const Kit_frame& frame, Kit_random& random, const Kit_stem& stem);

// A tapered closed tube through three centers, pointed at its end.
class Kit_limb
{
public:
    std::array<glm::vec3, 3> centers{glm::vec3{0.0f}, glm::vec3{0.5f, 0.6f, 0.0f}, glm::vec3{1.0f, 1.0f, 0.0f}}; // start, elbow and end
    std::array<float, 3>     radii  {0.1f, 0.075f, 0.045f};
    glm::vec3                side   {0.0f, 0.0f, 1.0f}; // horizontal and unit: the normal of the vertical plane through the centers
    int                      sides  {5};
    Kit_branch_w1            w1     {Kit_branch_w1::from_scope};
};
// The side of a limb between the two points; +Z of one straight up.
[[nodiscard]] auto get_kit_limb_side(const glm::vec3& start, const glm::vec3& end) -> glm::vec3;
// The arc length share of each center along the polyline.
[[nodiscard]] auto get_kit_arc_shares(const std::array<glm::vec3, 3>& centers) -> std::array<float, 3>;
void add_kit_limb(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_limb& limb);

// Empty when the piece can be made.
[[nodiscard]] auto check_kit_foliage(const Kit_foliage_clump& clump) -> std::string;
[[nodiscard]] auto check_kit_foliage(const Kit_foliage_tier& tier) -> std::string;
[[nodiscard]] auto check_kit_foliage(const Kit_trunk& trunk) -> std::string;
[[nodiscard]] auto check_kit_foliage(const Kit_stem& stem) -> std::string;
[[nodiscard]] auto check_kit_foliage(const Kit_limb& limb) -> std::string;

// One of the pieces above with the state of its draws.
template <typename Piece>
class Kit_foliage_part : public Kit_part_block
{
public:
    Kit_foliage_part(const Piece& piece, const Kit_random& random);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;
    [[nodiscard]] auto has_wind_branch() const -> bool override;

private:
    Piece      m_piece;
    Kit_random m_random; // before the first draw
};

} // namespace editor
