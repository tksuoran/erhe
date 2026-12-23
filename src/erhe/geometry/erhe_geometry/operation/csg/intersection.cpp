#include "erhe_geometry/operation/csg/intersection.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"

namespace erhe::geometry::operation {

class Intersection : public Geometry_operation
{
public:
    Intersection(const Geometry& lhs, const Geometry& rhs, Geometry& destination);

    void build(Boolean_mode mode);
};

Intersection::Intersection(const Geometry& lhs, const Geometry& rhs, Geometry& destination)
    : Geometry_operation{lhs, rhs, destination}
{
}

void Intersection::build(const Boolean_mode mode)
{
    run_mesh_boolean_operation("A*B", mode);

    //post_processing();
    interpolate_mesh_attributes();
}

void intersection(const Geometry& lhs, const Geometry& rhs, Geometry& destination, const Boolean_mode mode)
{
    Intersection operation{lhs, rhs, destination};
    operation.build(mode);
}


} // namespace erhe::geometry::operation
