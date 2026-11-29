#pragma once

#include <glm/glm.hpp>

#include <functional>
#include <span>
#include <vector>

namespace erhe::terrain {

// The iteration that solves the discrete Monge-Ampere equation of each level (doc/erhe/terrain.md "Area transport").
enum class Transport_iteration : unsigned int
{
    newton = 0,
    fixed_point
};

[[nodiscard]] auto c_str(Transport_iteration iteration) -> const char*;

// Where the solve is: handed to the cancel query at each level start and between iterations.
class Transport_progress
{
public:
    int level_index{0}; // 0 is the coarsest
    int level_count{0};
    int iteration  {0};
};

class Transport_parameters
{
public:
    double              tolerance               {0.1};  // largest |log(texture share / surface share)| over the triangles
    int                 max_iterations_per_level{50};
    int                 coarsest_cells          {32};   // a level is halved while both sides keep more cells than this
    Transport_iteration iteration               {Transport_iteration::newton};
    // Returns true to cancel; empty never cancels. Called on the solving thread.
    std::function<bool(const Transport_progress&)> cancel_requested;
};

// The area error of a map over the triangles: log(texture area share / surface area share).
class Area_error
{
public:
    double max_abs_log            {0.0}; // infinity when a triangle folds
    double rms_log                {0.0}; // infinity when a triangle folds
    double max_abs_quad_log       {0.0}; // the same per quad, the quantity the equation controls
    int    folded_triangle_count  {0}; // always 0 in a solve_area_transport() result
};

class Transport_level_report
{
public:
    int        cells_x          {0};
    int        cells_z          {0};
    int        iterations       {0};
    int        linear_iterations{0}; // newton only: the inner solves' iterations in total
    int        corrections      {0}; // defect corrections of the equation's targets
    int        relaxed_cells    {0}; // cells whose v the relaxation of the level's start changed
    double     relaxation_scale {1.0}; // under 1 when the last resort scaled the start's displacements
    Area_error start_error;
    Area_error end_error;
    bool       tolerance_reached{false};
    double     seconds          {0.0};
};

class Transport_result
{
public:
    // Per grid point (cells_x + 1) x (cells_z + 1), row major with z as the row, in grid spacings.
    std::vector<glm::dvec2>             displacements;
    Area_error                          planar_error; // of the zero displacement
    Area_error                          error;
    std::vector<Transport_level_report> levels;       // coarsest first
    int                                 relaxed_cells    {0}; // over all levels
    bool                                last_resort_used {false};
    bool                                tolerance_reached{false};
    bool                                cancelled        {false};
};

// The surface area per plan area of each cell, cells_x * cells_z values row major with z as the row; all positive.
[[nodiscard]] auto is_valid_density_grid(std::span<const double> densities, int cells_x, int cells_z) -> bool;

// The map from the rectangle onto itself that gives each cell texture area in proportion to its density.
// The densities pass is_valid_density_grid() (ERHE_VERIFY).
[[nodiscard]] auto solve_area_transport(
    std::span<const double>     densities,
    int                         cells_x,
    int                         cells_z,
    const Transport_parameters& parameters
) -> Transport_result;

// The area error of grid point displacements (in grid spacings) against the densities.
[[nodiscard]] auto measure_area_error(
    std::span<const double>     densities,
    int                         cells_x,
    int                         cells_z,
    std::span<const glm::dvec2> displacements
) -> Area_error;

}
