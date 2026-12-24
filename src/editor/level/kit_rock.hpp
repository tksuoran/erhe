#pragma once

#include "level/kit_part_list.hpp"
#include "level/kit_random.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

// A piece of rock, a block of the level kit (doc/editor/level_kit_shapes.md "Building blocks").

namespace editor {

class Kit_mesh_builder;

class Kit_rock_station
{
public:
    float t    {0.0f}; // share of the piece's height
    float scale{1.0f}; // of the footprint
};

class Kit_rock_form
{
public:
    std::span<const Kit_rock_station> stations{};         // the rings above the base ring, bottom to top; the last is the top face
    uint32_t                          side_min       {6};
    uint32_t                          side_range     {3};     // sides are side_min + [0, side_range)
    float                             height         {0.62f}; // per meter of size
    float                             depth          {0.85f}; // footprint depth over width
    float                             flare          {0.07f}; // the base ring's growth over the first station's
    float                             dip            {0.18f}; // strata dip at roughness 1, rise per meter
    float                             lean           {0.10f}; // drift of the top at roughness 1, per meter of height
    float                             top_tilt       {0.6f};  // slope of the top face at roughness 1
    float                             crown          {0.09f}; // rise of the top's apex over its ring, a share of the height; 0: a flat top face
    uint32_t                          fracture_one_in{4};     // one side in this many is a fracture plane
};

class Kit_rock_piece
{
public:
    glm::vec3 origin{0.0f}; // of the base ring, which lies in the plane y = origin.y
    float     size     {1.0f};
    float     turn     {0.0f};
    float     roughness{0.5f};
};

// Empty when the piece can be made.
[[nodiscard]] auto check_kit_rock_piece(const Kit_rock_form& form, const Kit_rock_piece& piece) -> std::string;
void add_kit_rock_piece(Kit_mesh_builder& builder, const Kit_frame& frame, Kit_random& random, const Kit_rock_form& form, const Kit_rock_piece& piece);
// How many draws add_kit_rock_piece() takes from random, whose state stays.
[[nodiscard]] auto get_kit_rock_draw_count(Kit_random random, const Kit_rock_form& form) -> int;

class Kit_rock_part : public Kit_part_block
{
public:
    // The stations of the form are not read.
    Kit_rock_part(std::vector<Kit_rock_station>&& stations, const Kit_rock_form& form, const Kit_rock_piece& piece, const Kit_random& random);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;

private:
    std::vector<Kit_rock_station> m_stations;
    Kit_rock_form                 m_form;
    Kit_rock_piece                m_piece;
    Kit_random                    m_random; // before the first draw
};

// A stone: a rock whose corners are cut by chamfers that run up it, so it shades round.
class Kit_stone_form
{
public:
    std::span<const Kit_rock_station> stations{};         // as those of a rock
    uint32_t                          side_min       {5};
    uint32_t                          side_range     {2};     // sides are side_min + [0, side_range)
    float                             depth          {0.85f}; // footprint depth over width
    float                             base_scale     {1.0f};  // the base ring's, of the footprint
    float                             chamfer_min    {0.1f};  // a corner's chamfer, share of the shorter edge beside it
    float                             chamfer_max    {0.2f};
    float                             variation      {0.3f};  // the sides' offsets at roughness 1
    float                             dip            {0.25f}; // strata dip at roughness 1, rise per meter
    float                             lean           {0.2f};  // drift of the top at roughness 1, per meter of height
    float                             top_tilt       {0.5f};  // slope of the top face at roughness 1; 0: a level top
    float                             crown          {0.0f};  // rise of the top's apex over its ring, a share of the height; 0: a flat top face
    uint32_t                          fracture_one_in{4};     // one side in this many is a fracture plane
};

class Kit_stone_piece
{
public:
    glm::vec3 origin      {0.0f}; // of the base ring, or the height of the lowest point of a tilted stone
    float     size        {1.0f}; // width of the footprint before its variation
    float     height      {0.5f};
    float     turn        {0.0f};
    float     roughness   {0.5f};
    float     tilt        {0.0f}; // radians, about a level axis
    float     tilt_azimuth{0.0f}; // of the axis
};

[[nodiscard]] auto check_kit_stone(const Kit_stone_form& form, const Kit_stone_piece& piece) -> std::string;
void add_kit_stone(Kit_mesh_builder& builder, const Kit_frame& frame, Kit_random& random, const Kit_stone_form& form, const Kit_stone_piece& piece);
[[nodiscard]] auto get_kit_stone_draw_count(Kit_random random, const Kit_stone_form& form) -> int;

class Kit_stone_part : public Kit_part_block
{
public:
    // The stations of the form are not read.
    Kit_stone_part(std::vector<Kit_rock_station>&& stations, const Kit_stone_form& form, const Kit_stone_piece& piece, const Kit_random& random);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;

private:
    std::vector<Kit_rock_station> m_stations;
    Kit_stone_form                m_form;
    Kit_stone_piece               m_piece;
    Kit_random                    m_random; // before the first draw
};

} // namespace editor
