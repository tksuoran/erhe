#include "tools/weld_state_cache.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_scene/mesh.hpp"

namespace editor {

auto Weld_state_cache::get(const erhe::scene::Mesh& mesh, const std::size_t primitive_index) -> const erhe::geometry::Weld_state&
{
    const erhe::primitive::Primitive_render_shape&   shape        = *mesh.get_primitives().at(primitive_index).primitive->render_shape;
    const std::shared_ptr<erhe::geometry::Geometry>& geometry     = shape.get_geometry_const();
    const erhe::geometry::Normal_style               normal_style = shape.get_normal_style();
    for (const Entry& entry : m_entries) {
        // Compares the owners: no reference is taken per frame.
        const bool is_same = !entry.geometry.owner_before(geometry) && !geometry.owner_before(entry.geometry);
        if (is_same && (entry.normal_style == normal_style)) {
            return *entry.state;
        }
    }
    std::erase_if(m_entries, [](const Entry& entry) { return entry.geometry.expired(); });
    Entry& entry = m_entries.emplace_back(Entry{.geometry = geometry, .normal_style = normal_style, .state = std::make_unique<erhe::geometry::Weld_state>()});
    erhe::geometry::compute_weld_state(*geometry, normal_style, *entry.state);
    return *entry.state;
}

void Weld_state_cache::on_geometry_changed(const erhe::scene::Mesh& mesh)
{
    for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh.get_primitives()) {
        if (!mesh_primitive.primitive || !mesh_primitive.primitive->render_shape) {
            continue;
        }
        const std::shared_ptr<erhe::geometry::Geometry>& geometry = mesh_primitive.primitive->render_shape->get_geometry_const();
        if (geometry) {
            on_geometry_changed(*geometry);
        }
    }
}

void Weld_state_cache::on_geometry_changed(const erhe::geometry::Geometry& geometry)
{
    std::erase_if(m_entries, [&geometry](const Entry& entry) { return entry.geometry.lock().get() == &geometry; });
}

void Weld_state_cache::clear()
{
    m_entries.clear();
}

} // namespace editor
