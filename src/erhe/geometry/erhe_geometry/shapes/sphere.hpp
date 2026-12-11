#pragma once

namespace GEO { class Mesh; }

namespace erhe::geometry::shapes {

// The fewest slices and stacks make_sphere() accepts (a closed polyhedron).
constexpr int sphere_min_slice_count = 3;
constexpr int sphere_min_stack_count = 2;

// Requires slice_count >= sphere_min_slice_count and stack_division >= sphere_min_stack_count.
void make_sphere(GEO::Mesh& mesh, float radius, unsigned int slice_count, unsigned int stack_division);

} // namespace erhe::geometry::shapes
