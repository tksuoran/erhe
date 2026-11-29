#pragma once

#include "erhe_terrain/area_transport.hpp"
#include "erhe_terrain/height_grid.hpp"
#include "erhe_terrain/terrain_curvature.hpp"

#include <glm/glm.hpp>

#include <functional>
#include <span>
#include <vector>

namespace erhe::terrain {

// The texture map of doc/erhe/terrain.md "Isotropic map": near area preserving, isotropic where the surface is flat.
class Isotropic_map_parameters
{
public:
    double               isotropy_weight         {0.3};   // the balance of isotropy against area where the flatness is 1
    Curvature_parameters curvature;
    double               tolerance               {1e-6};  // a level ends when the predicted decrease is under this times (energy + 1e-4 per m^2)
    int                  max_iterations_per_level{100};
    int                  coarsest_cells          {16};    // a level is halved while both sides keep more cells than this
    // Returns true to cancel; empty never cancels. Called on the solving thread before each iteration.
    std::function<bool(const Transport_progress&)> cancel_requested;
};

// A non-negative finite weight and tolerance, a non-negative limit, coarsest cells of at least 1, valid curvature.
[[nodiscard]] auto is_valid_isotropic_map_parameters(const Isotropic_map_parameters& parameters) -> bool;

// The quality of a texture map over the drawn triangles, each against its true shape on the surface.
class Texture_map_quality
{
public:
    double max_abs_log_area       {0.0}; // |log(texture area share / surface area share)|; infinity when a triangle folds
    double rms_log_area           {0.0};
    double max_log_anisotropy     {0.0}; // log(s1 / s2) of the two stretches; infinity when a triangle folds
    double rms_log_anisotropy     {0.0};
    double flat_max_log_anisotropy{0.0}; // the largest flatness * log(s1 / s2)
    double flat_rms_log_anisotropy{0.0}; // the root mean square of log(s1 / s2) weighted by the flatness
    int    folded_triangle_count  {0};
};

class Isotropic_level_report
{
public:
    int    cells_x          {0};
    int    cells_z          {0};
    int    iterations       {0};
    int    linear_iterations{0};   // conjugate gradient iterations in total
    double start_energy     {0.0}; // per square metre of the level's surface
    double end_energy       {0.0};
    double repair_scale     {1.0}; // under 1 when the prolonged start folded and was blended toward the planar map
    bool   converged        {false}; // the predicted decrease fell under the tolerance
    bool   stalled          {false}; // no step along the last direction lowered the energy
    double seconds          {0.0};
};

class Isotropic_map_result
{
public:
    // Per grid point (cells_x + 1) x (cells_z + 1), row major with z as the row, in grid spacings: as
    // Transport_result::displacements.
    std::vector<glm::dvec2>             displacements;
    Curvature_field                     curvature;
    Texture_map_quality                 planar_quality; // of the zero displacement
    Texture_map_quality                 quality;
    std::vector<Isotropic_level_report> levels;         // coarsest first
    double                              pinning_rotation{0.0}; // radians of the rigid fit that pinned the result
    double                              pinning_residual{0.0}; // rms distance from the planar positions after it, grid spacings
    bool                                converged       {false}; // on every level
    bool                                cancelled       {false};
};

// The grid passes is_valid_height_grid() and the parameters is_valid_isotropic_map_parameters() (ERHE_VERIFY).
// A cancelled result has no displacements; any other result has no folded triangle.
[[nodiscard]] auto solve_isotropic_map(const Height_grid& grid, const Isotropic_map_parameters& parameters) -> Isotropic_map_result;

// Of grid point displacements in grid spacings, with the flatness per grid point of compute_curvature().
[[nodiscard]] auto measure_texture_map(
    const Height_grid&          grid,
    std::span<const double>     flatness,
    std::span<const glm::dvec2> displacements
) -> Texture_map_quality;

}
