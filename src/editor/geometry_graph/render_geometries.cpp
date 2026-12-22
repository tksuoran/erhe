#include "geometry_graph/render_geometries.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/operation_timing.hpp"
#include "erhe_primitive/primitive.hpp"

#include <utility>

namespace editor {

auto make_render_geometry(const erhe::geometry::Geometry& source) -> std::shared_ptr<erhe::geometry::Geometry>
{
    std::shared_ptr<erhe::geometry::Geometry> render_geometry = std::make_shared<erhe::geometry::Geometry>(source.get_name());
    GEO::mat4f identity;
    identity.load_identity();
    {
        erhe::geometry::operation::Scoped_phase_timer phase_timer{"render_geometry_copy"};
        render_geometry->copy_with_transform(source, identity);
    }
    erhe::geometry::operation::Scoped_phase_timer phase_timer{"render_geometry_process"};
    render_geometry->process(
        {
            .flags =
                erhe::geometry::Geometry::process_flag_connect                            |
                erhe::geometry::Geometry::process_flag_build_edges                        |
                erhe::geometry::Geometry::process_flag_compute_facet_centroids            |
                erhe::geometry::Geometry::process_flag_compute_smooth_vertex_normals      |
                erhe::geometry::Geometry::process_flag_generate_facet_texture_coordinates |
                erhe::geometry::Geometry::process_flag_generate_tangents
        }
    );
    return render_geometry;
}

auto Preview_primitives::find(const std::shared_ptr<erhe::geometry::Geometry>& source) const -> std::shared_ptr<erhe::primitive::Primitive>
{
    const std::unordered_map<const erhe::geometry::Geometry*, Entry>::const_iterator i = m_entries.find(source.get());
    if ((i == m_entries.end()) || (i->second.source.lock() != source)) { // another geometry had this address
        return {};
    }
    return i->second.primitive.lock();
}

void Preview_primitives::set(const std::shared_ptr<erhe::geometry::Geometry>& source, const std::shared_ptr<erhe::primitive::Primitive>& primitive)
{
    m_entries.insert_or_assign(source.get(), Entry{.source = source, .primitive = primitive});
}

void Preview_primitives::remove_expired()
{
    std::erase_if(
        m_entries,
        [](const std::pair<const erhe::geometry::Geometry* const, Entry>& entry) -> bool {
            return entry.second.source.expired() || entry.second.primitive.expired();
        }
    );
}

Render_geometries::Render_geometries(Preview_primitives& preview_primitives)
    : m_preview_primitives{preview_primitives}
{
}

auto Render_geometries::get(const std::shared_ptr<erhe::geometry::Geometry>& source) -> std::shared_ptr<erhe::geometry::Geometry>
{
    std::shared_ptr<erhe::geometry::Geometry>& render_geometry = m_render_geometries[source];
    if (!render_geometry) {
        render_geometry = make_render_geometry(*source);
    }
    return render_geometry;
}

auto Render_geometries::get_preview_primitives() -> Preview_primitives&
{
    return m_preview_primitives;
}

void Render_geometries::clear()
{
    m_render_geometries.clear();
}

} // namespace editor
