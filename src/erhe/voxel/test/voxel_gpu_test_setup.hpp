#pragma once

// One-time setup of the erhe_voxel_gpu_tests fixtures, after Gpu_test_environment created the log sinks.

#include "erhe_geometry/geometry_log.hpp"
#include "erhe_geometry/geometry_serialization.hpp"
#include "erhe_voxel/voxel_log.hpp"

#include <geogram/basic/common.h>

#include <mutex>

namespace erhe::voxel::test {

inline void initialize_voxel_gpu_test_once()
{
    static std::once_flag s_once;
    std::call_once(
        s_once,
        []() {
            erhe::voxel::initialize_logging();
            erhe::geometry::initialize_logging();
            GEO::initialize(GEO::GEOGRAM_INSTALL_NONE);
            erhe::geometry::register_geogram_attribute_types();
        }
    );
}

} // namespace erhe::voxel::test
