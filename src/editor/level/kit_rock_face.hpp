#pragma once

#include "level/kit_random.hpp"

#include <glm/glm.hpp>

#include <span>
#include <string>
#include <vector>

// The points of a standing face of rock, a block of the level kit (doc/editor/level_kit_shapes.md "Building blocks").

namespace editor {

class Kit_rock_face_row
{
public:
    float y        {0.0f};
    float z        {0.0f}; // before the relief
    float jitter   {0.0f}; // the most a point moves up or down; 0: the row stays level
    int   patch_row{0};    // of the patches
};

// Moves the face by amount at its middle, falling off as a bell.
class Kit_rock_bulge
{
public:
    float x     {0.0f};
    float y     {0.0f};
    float radius{1.0f};
    float amount{0.0f};
};

// A grid over x from -length / 2 to length / 2 and the rows. The first and the last column keep the z of the rows, so faces
// of equal rows join.
class Kit_rock_face
{
public:
    std::span<const Kit_rock_face_row> rows{};              // bottom to top
    int                                columns     {8};     // cells along x
    float                              length      {4.0f};
    float                              relief      {0.5f};  // metres for an amount of 1 of the bulges, patches and features
    float                              side_jitter {0.0f};  // the most a point moves along x
    float                              noise       {0.0f};  // the most a point moves along z by itself
    std::span<const Kit_rock_bulge>    bulges{};
    float                              bulge_weight{1.0f};
    std::span<const float>             patches{};           // amounts: patch row after patch row, columns / patch_width + 1 in each
    int                                patch_width {1};     // columns
    std::span<const float>             features{};          // an amount for each column of points: a crack, a buttress
    float                              rim         {0.4f};  // the most the last row moves along z
    float                              least_z     {-1.0e6f};
};

[[nodiscard]] auto check_kit_rock_face(const Kit_rock_face& face) -> std::string;
[[nodiscard]] auto get_kit_rock_face_draw_count(const Kit_rock_face& face) -> int;
// Row after row, columns + 1 points in each.
void make_kit_rock_face(Kit_random& random, const Kit_rock_face& face, std::vector<glm::vec3>& out_points);

} // namespace editor
