#include "erhe_voxel/grid_function.hpp"
#include "erhe_voxel/voxel.hpp"

#include "erhe_sdf/sdf_glsl_emitter.hpp"
#include "erhe_verify/verify.hpp"

#include <cmath>
#include <utility>

namespace erhe::voxel {

namespace {

[[nodiscard]] auto make_bounds(const Grid& grid) -> erhe::math::Aabb
{
    const erhe::math::Aabb aabb = grid.get_aabb();
    if (!aabb.is_valid_3d()) {
        // No active voxel: no negative region. A zero-size box, since an invalid box means unbounded.
        return erhe::math::Aabb{.min = glm::vec3{0.0f}, .max = glm::vec3{0.0f}};
    }
    return erhe::sdf::bounds_grown(aabb, grid.get_background());
}

} // anonymous namespace

Grid_function::Grid_function(std::shared_ptr<const Grid> grid)
    : m_grid{std::move(grid)}
{
    ERHE_VERIFY(m_grid);
    m_bounds = make_bounds(*m_grid);
}

void Grid_function::evaluate(
    const std::span<const glm::vec3> positions,
    const std::span<float>           distances,
    const std::span<float>           ids,
    erhe::sdf::Sdf_scratch&
) const
{
    m_grid->sample(positions, distances);
    for (float& id : ids) {
        id = 0.0f;
    }
}

void Grid_function::get_lipschitz(
    std::span<const glm::vec3>,
    std::span<const float>,
    const std::span<float> bounds,
    erhe::sdf::Sdf_scratch&
) const
{
    // Each partial derivative of a trilinear sample interpolates edge differences of at most one voxel
    // (doc/erhe/voxel.md "Grid function"), so the gradient length is at most sqrt(3), reached at a corner.
    const float sqrt_3 = std::sqrt(3.0f);
    for (float& bound : bounds) {
        bound = sqrt_3;
    }
}

auto Grid_function::get_bounds() const -> erhe::math::Aabb
{
    return m_bounds;
}

auto Grid_function::is_exact() const -> bool
{
    return false;
}

auto Grid_function::get_clamp_distance() const -> float
{
    return m_grid->get_background();
}

void Grid_function::emit_glsl(erhe::sdf::Sdf_glsl_emitter& emitter) const
{
    // Phase 8b of doc/plans/geometry_graph/sdf3d.md reads the grid through PNanoVDB.
    emitter.set_unsupported("No preview for a grid function yet");
    emitter.set_body("    return vec2(1.0e10, 0.0);\n");
}

auto Grid_function::get_grid() const -> const std::shared_ptr<const Grid>&
{
    return m_grid;
}

} // namespace erhe::voxel
