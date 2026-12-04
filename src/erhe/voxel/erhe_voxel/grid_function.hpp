#pragma once

#include "erhe_sdf/sdf_function.hpp"

#include <memory>

namespace erhe::voxel {

class Grid;

// A grid as an erhe::sdf function: trilinear Grid::sample(), clamped to the narrow band (doc/erhe/voxel.md "Grid function").
class Grid_function : public erhe::sdf::Sdf_function
{
public:
    explicit Grid_function(std::shared_ptr<const Grid> grid);

    void evaluate(
        std::span<const glm::vec3> positions,
        std::span<float>           distances,
        std::span<float>           ids,
        erhe::sdf::Sdf_scratch&    scratch
    ) const override;
    void get_lipschitz(
        std::span<const glm::vec3> centers,
        std::span<const float>     radii,
        std::span<float>           bounds,
        erhe::sdf::Sdf_scratch&    scratch
    ) const override;
    [[nodiscard]] auto get_bounds        () const -> erhe::math::Aabb override;
    [[nodiscard]] auto is_exact          () const -> bool override;
    [[nodiscard]] auto get_clamp_distance() const -> float override; // the grid's background
    void emit_glsl(erhe::sdf::Sdf_glsl_emitter& emitter) const override;

    [[nodiscard]] auto get_grid() const -> const std::shared_ptr<const Grid>&;

private:
    std::shared_ptr<const Grid> m_grid;
    erhe::math::Aabb            m_bounds; // computed once; the grid is immutable
};

} // namespace erhe::voxel
