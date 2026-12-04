#pragma once

// Private to erhe_voxel: shared by voxel.cpp and sdf_rasterize.cpp; pulls in OpenVDB.

#include "erhe_verify/verify.hpp"

#include <openvdb/openvdb.h>

#include <mutex>

namespace erhe::voxel {

// Defined in voxel_log.cpp: forwards OpenVDB log output to log_openvdb.
void register_openvdb_log_sink();

// openvdb::initialize() is idempotent but not free; run it once.
inline void ensure_openvdb_initialized()
{
    static std::once_flag once{};
    std::call_once(once, [](){
        openvdb::initialize();
        register_openvdb_log_sink();
    });
}

[[nodiscard]] inline auto make_transform(const float voxel_size) -> openvdb::math::Transform::Ptr
{
    return openvdb::math::Transform::createLinearTransform(static_cast<double>(voxel_size));
}

class Grid_impl
{
public:
    Grid_impl(openvdb::FloatGrid::Ptr grid, const int narrow_band_width)
        : m_grid             {grid}
        , m_narrow_band_width{narrow_band_width}
    {
        ERHE_VERIFY(m_grid);
        m_grid->setGridClass(openvdb::GRID_LEVEL_SET);
    }

    [[nodiscard]] auto grid() const -> openvdb::FloatGrid::Ptr
    {
        return m_grid;
    }
    [[nodiscard]] auto narrow_band_width() const -> int
    {
        return m_narrow_band_width;
    }
    [[nodiscard]] auto voxel_size() const -> float
    {
        return static_cast<float>(m_grid->voxelSize().x());
    }

private:
    openvdb::FloatGrid::Ptr m_grid;
    int                     m_narrow_band_width;
};

} // namespace erhe::voxel
