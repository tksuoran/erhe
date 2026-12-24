#pragma once

#include "erhe_geometry/corner_frame.hpp"

#include <cstddef>
#include <memory>
#include <vector>

namespace erhe::geometry { class Geometry; }
namespace erhe::scene    { class Mesh; }

namespace editor {

// The welded corners and hard edges the component modes draw, rebuilt at the first use after a change
// (doc/editor/mesh_component_selection.md "Welded corners and hard edges").
class Weld_state_cache
{
public:
    // The mesh primitive must have a render shape with a Geometry. The reference is valid until the next get().
    [[nodiscard]] auto get(const erhe::scene::Mesh& mesh, std::size_t primitive_index) -> const erhe::geometry::Weld_state&;

    void on_geometry_changed(const erhe::scene::Mesh& mesh); // its Geometry objects or their values changed
    void on_geometry_changed(const erhe::geometry::Geometry& geometry);
    void clear              ();

private:
    class Entry
    {
    public:
        std::weak_ptr<erhe::geometry::Geometry> geometry;
        erhe::geometry::Normal_style            normal_style{erhe::geometry::Normal_style::corner_normals};
        std::unique_ptr<erhe::geometry::Weld_state> state;
    };

    std::vector<Entry> m_entries;
};

} // namespace editor
