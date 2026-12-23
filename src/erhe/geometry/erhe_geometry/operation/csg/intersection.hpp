#pragma once

#include "erhe_geometry/operation/csg/boolean_mode.hpp"

namespace erhe::geometry { class Geometry; }

namespace erhe::geometry::operation {

void intersection(const Geometry& lhs, const Geometry& rhs, Geometry& destination, Boolean_mode mode);

} // namespace erhe::geometry::operation
