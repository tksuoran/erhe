#pragma once

#include "level/kit_part_blocks.hpp"
#include "level/kit_region_section.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// Blocks over 2D regions (doc/editor/level_kit_shapes.md "Regions"); that of a sweep is Kit_sweep_part.

namespace editor {

enum class Kit_region_end : unsigned int {
    closed = 0, // the region
    open        // nothing
};

// Where the extrusion of a region lies in its frame, as Kit_extrusion_shape has it.
class Kit_region_extrusion_shape
{
public:
    Kit_axis          axis     {Kit_axis::z};
    float             front    {0.5f}; // along the axis; the front faces away from the back
    float             back     {-0.5f};
    float             taper    {0.0f}; // meters that the edges of the front are inside of those of the back, below 0 the other way; the region is the wider end
    Kit_extrusion_map map      {Kit_extrusion_map::around};
    Kit_map_space     map_space{Kit_map_space::part}; // of the two ends
    Kit_region_end    front_end{Kit_region_end::closed};
    Kit_region_end    back_end {Kit_region_end::closed};
    int               front_slot{c_kit_part_own_slot};
    int               back_slot {c_kit_part_own_slot};
    int               hole_slot {c_kit_part_own_slot}; // of the sides on the edges of holes
};

// The sides of a loop are one facet for each of its edges, in the order of Kit_region_section::edges; then the back, then the front.
class Kit_region_extrusion_part : public Kit_part_block
{
public:
    // The narrow end, by the points of the section.
    class Narrow
    {
    public:
        std::vector<glm::vec2>             points;
        std::vector<std::vector<uint32_t>> pieces;
    };

    Kit_region_extrusion_part(Kit_region_section&& section, Narrow&& narrow, const Kit_region_extrusion_shape& shape);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;
    [[nodiscard]] auto get_slot_count() const -> std::size_t override;
    [[nodiscard]] auto get_section() const -> const Kit_region_section& { return m_section; }

private:
    Kit_region_section         m_section;
    Narrow                     m_narrow; // empty: the extrusion has no taper
    Kit_region_extrusion_shape m_shape;
};

// Returns why there is none, else empty. Takes geogram_lock().
[[nodiscard]] auto make_kit_region_extrusion(
    const std::shared_ptr<const erhe::geometry::Region_2d>& region,
    const Kit_region_extrusion_shape&                       shape,
    std::shared_ptr<const Kit_region_extrusion_part>&       out_part
) -> std::string;

// A region of points (radius, y) around the y of the frame: a surface of its own for each loop, or for each way of a loop from the axis
// to the axis.
class Kit_region_lathe_part : public Kit_part_block
{
public:
    class Surface
    {
    public:
        Kit_lathe_part part;
        std::size_t    loop      {0}; // of the section
        uint32_t       first_edge{0}; // of the loop, which the surface follows from there; a flat end on the axis is an edge too
        uint32_t       edge_count{0};
    };

    Kit_region_lathe_part(Kit_region_section&& section, std::vector<Surface>&& surfaces);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;
    [[nodiscard]] auto get_section () const -> const Kit_region_section& { return m_section; }
    [[nodiscard]] auto get_surfaces() const -> const std::vector<Surface>& { return m_surfaces; }

private:
    void tag_surface(Kit_mesh_builder& builder, const Surface& surface, uint32_t first_facet) const;

    Kit_region_section   m_section;
    std::vector<Surface> m_surfaces;
};

// The lathe gives the points around; its ends are not read. Returns why there is none, else empty.
[[nodiscard]] auto make_kit_region_lathe(
    const std::shared_ptr<const erhe::geometry::Region_2d>& region,
    const std::shared_ptr<const Kit_profile>&     plan,
    const std::shared_ptr<const Kit_profile>&     scales,
    const Kit_lathe&                              lathe,
    std::shared_ptr<const Kit_region_lathe_part>& out_part
) -> std::string;

} // namespace editor
