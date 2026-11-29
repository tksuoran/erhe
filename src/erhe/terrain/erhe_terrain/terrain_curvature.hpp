#pragma once

#include "erhe_terrain/height_grid.hpp"

#include <cstdint>
#include <vector>

namespace erhe::terrain {

// Pass 1 of the isotropic map (doc/erhe/terrain.md "Curvature pass").
class Curvature_parameters
{
public:
    double smoothing_radius{3.0};  // metres along the surface: the standard deviation of the smoothing
    double turning_radius  {16.0}; // metres: the flatness is halfway to the floor at curvature 1 / turning_radius^2
    double flatness_floor  {0.05};
};

// Positive finite radii (the smoothing radius may be 0) and a floor in [0, 1].
[[nodiscard]] auto is_valid_curvature_parameters(const Curvature_parameters& parameters) -> bool;

// Per grid point, row major with z as the row.
class Curvature_field
{
public:
    std::vector<std::uint8_t> defined;      // 1 at an interior point whose six triangles are drawn
    std::vector<double>       angle_defect; // radians, 2 pi less the angles at the point; 0 where not defined
    std::vector<double>       area;         // square metres: a third of the drawn triangles at the point
    std::vector<double>       curvature;    // 1 / m^2: the smoothed Gaussian curvature
    std::vector<double>       flatness;     // in [flatness_floor, 1]
};

// The grid passes is_valid_height_grid() and the parameters is_valid_curvature_parameters() (ERHE_VERIFY).
void compute_curvature(const Height_grid& grid, const Curvature_parameters& parameters, Curvature_field& out);

// The flatness of a smoothed Gaussian curvature.
[[nodiscard]] auto get_flatness(double curvature, const Curvature_parameters& parameters) -> double;

}
