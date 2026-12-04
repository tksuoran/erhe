#pragma once

#include "erhe_sdf/sdf_function.hpp"

#include <memory>
#include <mutex>

namespace erhe::sdf {
    class Sdf_glsl_buffer_data;
}

namespace erhe::voxel {

class Grid;
enum class Nanovdb_value_type : unsigned int;

// A grid as an erhe::sdf function: trilinear Grid::sample(), clamped to the narrow band (doc/erhe/voxel.md "Grid function").
class Grid_function : public erhe::sdf::Sdf_function
{
public:
    explicit Grid_function(std::shared_ptr<const Grid> grid); // emits c_preview_value_type
    Grid_function(std::shared_ptr<const Grid> grid, Nanovdb_value_type value_type);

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

    [[nodiscard]] auto get_grid      () const -> const std::shared_ptr<const Grid>&;
    [[nodiscard]] auto get_value_type() const -> Nanovdb_value_type;

private:
    [[nodiscard]] auto get_nanovdb_data() const -> std::shared_ptr<const erhe::sdf::Sdf_glsl_buffer_data>;

    std::shared_ptr<const Grid> m_grid;
    erhe::math::Aabb            m_bounds; // computed once; the grid is immutable
    Nanovdb_value_type          m_value_type;
    mutable std::mutex          m_nanovdb_mutex;
    mutable std::shared_ptr<const erhe::sdf::Sdf_glsl_buffer_data> m_nanovdb_data; // set on the first emit_glsl()
};

} // namespace erhe::voxel
